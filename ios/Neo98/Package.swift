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
    // Only list known launch targets with their game data present.
    var hasElementalArts: Bool {
        ["FT.exe", "game00.dat", "game01.dat", "Arts.dat"].allSatisfy {
            FileManager.default.fileExists(atPath: drive.appendingPathComponent("Elemarts/" + $0).path)
        }
    }
    var languageName: String {
        ["CN": "简体中文", "TW": "繁體中文", "EN": "English", "DE": "Deutsch", "ES": "Español"][language] ?? "Windows 98 SE"
    }
    var size: String { ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file) }

    static func installed() -> [Self] {
        let fm = FileManager.default
        let folders = (try? fm.contentsOfDirectory(at: root, includingPropertiesForKeys: nil,
                                                   options: .skipsHiddenFiles)) ?? []
        return folders.compactMap { url -> Self? in
            guard let uuid = UUID(uuidString: url.lastPathComponent),
                  let data = try? Data(contentsOf: url.appendingPathComponent("Machine.json")),
                  let machine = try? JSONDecoder().decode(Self.self, from: data), machine.id == uuid,
                  fm.fileExists(atPath: machine.drive.appendingPathComponent(".neo98-setup.json").path)
            else { return nil }
            return machine
        }.sorted { $0.created > $1.created }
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

private struct Member {
    let index: Int32
    let path: String
    let bytes: UInt64
    var directory: Bool { path.hasSuffix("/") }

    init(zip: OpaquePointer, index: Int32) throws {
        var length: UInt64 = 0
        guard let raw = n98_zip_entry(zip, index, &length), let path = String(validatingUTF8: raw),
              !path.contains("\\"), !path.contains(":"), !path.unicodeScalars.contains(where: { $0.value < 32 })
        else { throw ImportError.unsafe }
        let name = path.hasSuffix("/") ? path.dropLast() : path[...]
        let parts = name.split(separator: "/", omittingEmptySubsequences: false)
        guard parts.count <= 256, parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." && $0.utf8.count <= 255 })
        else { throw ImportError.unsafe }
        self.index = index
        self.path = path
        self.bytes = length
    }

    func stream(_ zip: OpaquePointer, into body: (Data) throws -> Void) throws {
        // The ZIP is still a file-provider document. Recheck the entry before reading.
        let current = try Member(zip: zip, index: index)
        guard current.path == path, current.bytes == bytes, n98_zip_begin(zip) == 1 else { throw ImportError.damaged }
        var count: UInt64 = 0
        var buffer = Data(count: max(1, Int(min(bytes, 256 * 1024))))
        do {
            while true {
                try Task.checkCancellation()
                let read = buffer.withUnsafeMutableBytes { n98_zip_read(zip, $0.baseAddress, UInt32($0.count)) }
                guard read >= 0, UInt64(read) <= bytes - count else { throw ImportError.damaged }
                if read == 0 { break }
                try body(buffer.prefix(Int(read)))
                count += UInt64(read)
            }
        } catch {
            _ = n98_zip_end(zip)
            throw error
        }
        guard n98_zip_end(zip) == 1, count == bytes else { throw ImportError.damaged }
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

    private static func unpack(_ source: URL, progress: Progress) throws -> Machine {
        guard let zip = n98_zip_open(source.path) else { throw ImportError.damaged }
        defer { n98_zip_close(zip) }
        var members: [Member] = []
        var names = Set<String>()
        var manifest: Manifest?
        var total: UInt64 = 0
        for i in 0..<n98_zip_count(zip) {
            try Task.checkCancellation()
            let item = try Member(zip: zip, index: i)
            let key = String(item.directory ? item.path.dropLast() : item.path[...])
                .precomposedStringWithCanonicalMapping.folding(options: .caseInsensitive, locale: Locale(identifier: "en_US_POSIX"))
            guard names.insert(key).inserted else { throw ImportError.unsafe }
            if item.path == "Neo98.json" {
                guard item.bytes <= 64 << 20 else { throw ImportError.damaged }
                var data = Data()
                try item.stream(zip) { data.append($0) }
                manifest = try? JSONDecoder().decode(Manifest.self, from: data)
            } else {
                guard item.path.hasPrefix("C/") || item.path == "C.registry" else { throw ImportError.incompatible }
                guard item.bytes <= UInt64(Int64.max) - total else { throw ImportError.space }
                total += item.bytes
                members.append(item)
            }
        }
        guard let manifest, manifest.format == "neo98-system", manifest.version == 1 else { throw ImportError.incompatible }
        guard manifest.entries.count == members.count,
              members.allSatisfy({ manifest.entries[$0.path] != nil }),
              manifest.entries["C/"] != nil else { throw ImportError.damaged }
        for name in ["C/WINDOWS/EXPLORER.EXE", "C/WINDOWS/USER.DAT", "C/WINDOWS/SYSTEM.DAT",
                     "C/WINDOWS/FONTS/VGAFIX.FON", "C/.neo98-setup.json", "C/.neo98-index"] {
            if manifest.entries[name]?.sha256 == nil { throw ImportError.missing(name) }
        }

        let fm = FileManager.default
        let machine = Machine(id: UUID(), title: source.deletingPathExtension().lastPathComponent,
                              language: manifest.language ?? "", bytes: Int64(total), created: Date())
        var root = Machine.root
        try fm.createDirectory(at: root, withIntermediateDirectories: true)
        var attributes = URLResourceValues()
        attributes.isExcludedFromBackup = true
        try root.setResourceValues(attributes)
        if let free = try fm.attributesOfFileSystem(forPath: root.path)[.systemFreeSize] as? NSNumber,
           total + UInt64(members.count) * 4096 > free.uint64Value { throw ImportError.space }
        let stage = root.appendingPathComponent(".import-" + machine.id.uuidString, isDirectory: true)
        try fm.createDirectory(at: stage, withIntermediateDirectories: false)
        defer { try? fm.removeItem(at: stage) }

        var done: UInt64 = 0
        let hex = Array("0123456789abcdef".utf8)
        for (i, member) in members.enumerated() {
            try Task.checkCancellation()
            try autoreleasepool {
                guard let entry = manifest.entries[member.path] else { throw ImportError.damaged }
                let url = stage.appendingPathComponent(member.path, isDirectory: member.directory)
                try fm.createDirectory(at: member.directory ? url : url.deletingLastPathComponent(), withIntermediateDirectories: true)
                if member.directory { return }
                guard let expected = entry.sha256, expected.utf8.count == 64 else { throw ImportError.damaged }
                guard !fm.fileExists(atPath: url.path) else { throw ImportError.unsafe }
                guard fm.createFile(atPath: url.path, contents: nil) else { throw ImportError.space }
                let output = try FileHandle(forWritingTo: url)
                var hash = SHA256()
                do {
                    try member.stream(zip) { data in
                        try output.write(contentsOf: data)
                        hash.update(data: data)
                    }
                    try output.close()
                } catch {
                    try? output.close()
                    throw error
                }
                let actual = hash.finalize().flatMap { [hex[Int($0 >> 4)], hex[Int($0 & 15)]] }
                guard actual.elementsEqual(expected.utf8) else { throw ImportError.checksum(member.path) }
                try fm.setAttributes([.posixPermissions: entry.readonly == true ? 0o400 : 0o600,
                                      .modificationDate: Date(timeIntervalSince1970: Double(entry.mtime_ns) / 1e9)],
                                     ofItemAtPath: url.path)
            }
            done += member.bytes
            if i % 64 == 0 { progress(0.98 * Double(done) / Double(max(total, 1))) }
        }
        let marker = stage.appendingPathComponent("C/.neo98-setup.json")
        guard var record = try JSONSerialization.jsonObject(with: Data(contentsOf: marker)) as? [String: Any]
        else { throw ImportError.damaged }
        if record["registry_journal"] != nil {
            guard manifest.entries["C.registry"] != nil else { throw ImportError.missing("C.registry") }
            record["registry_journal"] = machine.folder.appendingPathComponent("C.registry").path
            try JSONSerialization.data(withJSONObject: record).write(to: marker, options: .atomic)
        }
        for directory in members.filter(\.directory).sorted(by: { $0.path.count > $1.path.count }) {
            if let stamp = manifest.entries[directory.path]?.mtime_ns {
                try fm.setAttributes([.modificationDate: Date(timeIntervalSince1970: Double(stamp) / 1e9)],
                                     ofItemAtPath: stage.appendingPathComponent(directory.path).path)
            }
        }
        try JSONEncoder().encode(machine).write(to: stage.appendingPathComponent("Machine.json"), options: .atomic)
        try Task.checkCancellation()
        try fm.moveItem(at: stage, to: machine.folder)
        progress(1)
        return machine
    }
}
