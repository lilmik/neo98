// SPDX-License-Identifier: GPL-2.0-or-later
import CryptoKit
import Foundation

struct Machine: Codable, Identifiable, Equatable {
    let id: UUID
    let title: String
    let language: String
    let bytes: Int64
    let created: Date

    static var root: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Systems", isDirectory: true)
    }

    var folder: URL { Self.root.appendingPathComponent(id.uuidString, isDirectory: true) }
    var drive: URL { folder.appendingPathComponent("C", isDirectory: true) }
    var hasElementalArts: Bool { n98_has_elemental_arts(drive.path) != 0 }

    static func installed() -> [Self] {
        final class Library {
            var decoded: [Machine] = [], sorted: [Machine] = []
        }
        let library = Library()
        n98_installed(root.path, Unmanaged.passUnretained(library).toOpaque(), { context, path, name in
            guard let context, let path, let name, let uuid = UUID(uuidString: String(cString: name)),
                  let data = try? Data(contentsOf: URL(fileURLWithPath: String(cString: path))),
                  let machine = try? JSONDecoder().decode(Machine.self, from: data), machine.id == uuid
            else { return .nan }
            Unmanaged<Library>.fromOpaque(context).takeUnretainedValue().decoded.append(machine)
            return machine.created.timeIntervalSince1970
        }, { context, index in
            guard let context else { return }
            let items = Unmanaged<Library>.fromOpaque(context).takeUnretainedValue()
            items.sorted.append(items.decoded[index])
        })
        return library.sorted
    }
}

private enum ImportError: LocalizedError {
    case damaged, incompatible, unsafe, space, checksum(String), missing(String)
    var errorDescription: String? {
        switch self {
        case .damaged: return "无法读取 ZIP，请检查文件是否完整。"
        case .incompatible: return "请选择由 Neo98 导出的系统 ZIP。安装光盘和普通文件压缩包不能直接运行。"
        case .unsafe: return "系统包中有重复路径、不支持的文件或不安全的目录。"
        case .space: return "存储空间不足，请腾出空间后重试。"
        case .checksum(let name): return "文件校验未通过\n\(name)"
        case .missing(let name): return "系统包缺少必要文件\n\(name)"
        }
    }
}

private struct Manifest: Decodable {
    struct Entry: Decodable {
        let mtime_ns: Int64
        let readonly: Bool?
        let sha256: String?
    }
    let format: String
    let version: Int
    let language: String?
    let entries: [String: Entry]
}

// Per-import adapters for Foundation's JSON and Unicode semantics and
// CryptoKit's streaming SHA-256. C++ owns the ZIP, staging and commit.
private final class PackageCodecs {
    let progress: PackageImporter.Progress
    var manifest: Manifest?
    private var sha = SHA256()

    init(_ progress: @escaping PackageImporter.Progress) { self.progress = progress }

    private static func from(_ context: UnsafeMutableRawPointer?) -> PackageCodecs {
        Unmanaged<PackageCodecs>.fromOpaque(context!).takeUnretainedValue()
    }

    var hooks: N98PackageHooks {
        var io = N98PackageHooks()
        io.context = Unmanaged.passUnretained(self).toOpaque()
        io.cancelled = { _ in Task.isCancelled ? 1 : 0 }
        io.progress = { context, value in PackageCodecs.from(context).progress(value) }
        io.canonical_name = { raw in
            autoreleasepool {
                guard let raw, let name = String(validatingUTF8: raw) else { return nil }
                return strdup(name.precomposedStringWithCanonicalMapping
                    .folding(options: .caseInsensitive, locale: Locale(identifier: "en_US_POSIX"))
                    .precomposedStringWithCanonicalMapping)
            }
        }
        io.metadata = { context, name, stamp, readonly, digest in
            guard let name, let entry = PackageCodecs.from(context).manifest?.entries[String(cString: name)]
            else { return 0 }
            stamp?.pointee = entry.mtime_ns
            readonly?.pointee = entry.readonly == true ? 1 : 0
            if let hash = entry.sha256, hash.utf8.count == 64, let digest {
                hash.withCString { digest.update(from: $0, count: 64) }
            }
            return 1
        }
        io.update = { context, bytes, count in
            PackageCodecs.from(context).sha.update(bufferPointer: UnsafeRawBufferPointer(start: bytes, count: count))
        }
        io.finish = { context, output in
            let codecs = PackageCodecs.from(context)
            _ = codecs.sha.finalize().withUnsafeBytes { bytes in
                bytes.copyBytes(to: UnsafeMutableRawBufferPointer(start: output, count: bytes.count))
            }
            codecs.sha = SHA256()
        }
        return io
    }
}

enum PackageImporter {
    typealias Progress = @Sendable (Double) -> Void

    static func restore(_ source: URL, progress: @escaping Progress) throws -> Machine {
        let scoped = source.startAccessingSecurityScopedResource()
        defer { if scoped { source.stopAccessingSecurityScopedResource() } }
        var coordinationError: NSError?
        var result: Result<Machine, Error>?
        NSFileCoordinator().coordinate(readingItemAt: source, options: .withoutChanges, error: &coordinationError) { url in
            result = Result { try unpack(url, progress: progress) }
        }
        if let failure = coordinationError { throw failure }
        guard let result else { throw ImportError.damaged }
        return try result.get()
    }

    private static func unpack(_ source: URL, progress: @escaping Progress) throws -> Machine {
        let codecs = PackageCodecs(progress)
        var io = codecs.hooks
        guard let package = n98_package_create(&io) else { throw ImportError.damaged }
        defer { withExtendedLifetime(codecs) { n98_package_close(package) } }
        func check(_ status: Int32) throws {
            switch Int(status) {
            case N98PackageOK: return
            case N98PackageCancelled: throw CancellationError()
            case N98PackageUnsafe: throw ImportError.unsafe
            case N98PackageSpace: throw ImportError.space
            case N98PackageIncompatible: throw ImportError.incompatible
            case N98PackageMissing: throw ImportError.missing(String(cString: n98_package_detail(package)))
            case N98PackageChecksum: throw ImportError.checksum(String(cString: n98_package_detail(package)))
            default: throw ImportError.damaged
            }
        }

        try check(n98_package_scan(package, source.path))
        var length = 0
        guard let bytes = n98_package_manifest(package, &length),
              let manifest = try? JSONDecoder().decode(Manifest.self, from: Data(bytes: bytes, count: length)),
              !manifest.format.utf8.contains(0) else { throw ImportError.incompatible }
        codecs.manifest = manifest
        let machine = Machine(id: UUID(), title: source.deletingPathExtension().lastPathComponent,
                              language: manifest.language ?? "", bytes: n98_package_bytes(package), created: Date())
        var root = Machine.root
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        var attributes = URLResourceValues()
        attributes.isExcludedFromBackup = true
        try root.setResourceValues(attributes)

        try check(n98_package_extract(package, manifest.format, Int64(manifest.version),
                                      manifest.entries.count, machine.folder.path))
        let stage = URL(fileURLWithPath: String(cString: n98_package_stage(package)), isDirectory: true)
        let marker = stage.appendingPathComponent("C/.neo98-setup.json")
        guard var record = try JSONSerialization.jsonObject(with: Data(contentsOf: marker)) as? [String: Any]
        else { throw ImportError.damaged }
        if record["registry_journal"] != nil {
            guard let journal = n98_package_journal(package) else { throw ImportError.missing("C.registry") }
            record["registry_journal"] = String(cString: journal)
            try JSONSerialization.data(withJSONObject: record).write(to: marker, options: .atomic)
        }
        try JSONEncoder().encode(machine).write(to: stage.appendingPathComponent("Machine.json"), options: .atomic)
        try check(n98_package_commit(package))
        return machine
    }
}
