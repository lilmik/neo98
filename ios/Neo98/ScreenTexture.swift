// SPDX-License-Identifier: GPL-2.0-or-later
import CoreVideo
import Flutter
import Foundation
#if NEO98_DEVICE_TESTING
import CoreImage
#endif

/// Only the Windows thread fills the pool. Flutter may retain a presented
/// IOSurface across several raster frames and must never see mutable guest RAM.
final class ScreenTexture: NSObject, FlutterTexture, @unchecked Sendable {
    private let mutex = NSLock()
    private var front: CVPixelBuffer?
    private var pool: CVPixelBufferPool?
    private var extent = CGSize.zero

    func copyPixelBuffer() -> Unmanaged<CVPixelBuffer>? {
        mutex.lock()
        defer { mutex.unlock() }
        guard let front else { return nil }
        return Unmanaged.passRetained(front)
    }

    #if NEO98_DEVICE_TESTING
    private var path = "pending"
    var lastDisplayPath: String {
        mutex.lock()
        defer { mutex.unlock() }
        return path
    }

    // Only capture the test's own Windows texture. A system screenshot
    // could include notifications or another app in a split-screen window.
    func saveTestFrame(to url: URL) throws {
        guard let image = copyPixelBuffer()?.takeRetainedValue() else { return }
        try CIContext().writePNGRepresentation(of: CIImage(cvPixelBuffer: image), to: url,
                                               format: .RGBA8, colorSpace: CGColorSpaceCreateDeviceRGB())
    }
    #endif

    enum Delivery {
        case frame(CGSize), unchanged, retry
    }

    // One retained object owns the pool buffer until the GPU has finished.
    // It is safe for the completion to run before the submitting call returns.
    private final class Pending: @unchecked Sendable {
        let finish: (Bool, String) -> Void
        init(_ finish: @escaping (Bool, String) -> Void) { self.finish = finish }
    }
    private var metal = false
    func configure() { metal = neo98_enable_metal_display() != 0 }

    func present(_ deliver: @escaping (Delivery) -> Void) {
        guard neo98_frame_ready() != 0 else { return deliver(.retry) }
        var w: Int32 = 0, h: Int32 = 0
        neo98_extent(&w, &h)
        guard (1...4096).contains(w), (1...4096).contains(h) else { return deliver(.retry) }
        let size = CGSize(width: Int(w), height: Int(h))
        if pool == nil || size != extent {
            let attributes: [String: Any] = [
                kCVPixelBufferWidthKey as String: Int(w),
                kCVPixelBufferHeightKey as String: Int(h),
                kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
                kCVPixelBufferMetalCompatibilityKey as String: true,
                kCVPixelBufferIOSurfacePropertiesKey as String: [String: Any]()
            ]
            guard CVPixelBufferPoolCreate(nil, nil, attributes as CFDictionary, &pool) == kCVReturnSuccess
            else { return deliver(.retry) }
            extent = size
        }
        let limit = [kCVPixelBufferPoolAllocationThresholdKey as String: 3] as CFDictionary
        var next: CVPixelBuffer?
        guard let pool, CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(nil, pool, limit, &next) == kCVReturnSuccess,
              let next else { return deliver(.retry) }
        let pending = Pending { [self] success, source in
            guard success else { return deliver(.retry) }
            mutex.lock()
            front = next
            #if NEO98_DEVICE_TESTING
            path = source
            #endif
            mutex.unlock()
            deliver(.frame(size))
        }
        if metal {
            let retained = Unmanaged.passRetained(pending)
            let result = neo98_present_metal(next, retained.toOpaque()) { context, success in
                guard let context else { return }
                Unmanaged<Pending>.fromOpaque(context).takeRetainedValue().finish(success != 0, "metal-texture")
            }
            if result == 2 { return }
            retained.release()
            if result == 1 { return pending.finish(true, "metal-shared") }
            if result == 0 { return deliver(.unchanged) }
        }
        // No Metal device or a frame whose memory cannot be shared safely.
        guard CVPixelBufferLockBaseAddress(next, []) == kCVReturnSuccess else { return deliver(.retry) }
        guard let dest = CVPixelBufferGetBaseAddress(next) else {
            CVPixelBufferUnlockBaseAddress(next, [])
            return deliver(.retry)
        }
        let copied = neo98_copy_frame(dest.assumingMemoryBound(to: UInt8.self),
                                      Int32(CVPixelBufferGetBytesPerRow(next)), w, h)
        CVPixelBufferUnlockBaseAddress(next, [])
        pending.finish(copied == 1, "cpu")
    }
}
