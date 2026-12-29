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
    func configure() { _ = neo98_enable_display() }

    func present(_ deliver: @escaping (Delivery) -> Void) {
        var w: Int32 = 0, h: Int32 = 0
        guard n98_frame_extent(&w, &h) else { return deliver(.retry) }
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
        let retained = Unmanaged.passRetained(pending)
        let result = neo98_present(Unmanaged.passUnretained(next).toOpaque(), retained.toOpaque()) { context, success in
            guard let context else { return }
            Unmanaged<Pending>.fromOpaque(context).takeRetainedValue().finish(success != 0, "metal-texture")
        }
        if Int(result) == N98DisplaySubmitted { return }
        retained.release()
        switch Int(result) {
        case N98DisplayReady: pending.finish(true, "metal-shared")
        case N98DisplayCopied: pending.finish(true, "cpu")
        case N98DisplayUnchanged: deliver(.unchanged)
        default: deliver(.retry)
        }
    }
}
