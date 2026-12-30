// SPDX-License-Identifier: GPL-2.0-or-later
import CoreVideo
import AVFoundation
import UIKit
import Flutter
import Foundation
#if NEO98_DEVICE_TESTING
import CoreImage
#endif

// Flutter positions and clips this view. A new Windows frame only hands
// the completed IOSurface to the compositor. No second bitmap is created.
@MainActor
final class GuestPlaneFactory: NSObject, @preconcurrency FlutterPlatformViewFactory {
    weak var texture: ScreenTexture? {
        didSet {
            if let oldValue, oldValue !== texture {
                oldValue.setDirectPlaneAttached(false)
                plane?.stop()
            }
            updatePoolLimit()
        }
    }
    weak var plane: GuestPlane? {
        didSet {
            if oldValue !== plane { oldValue?.stop() }
            updatePoolLimit()
        }
    }
    var fallback: (() -> Void)?

    private func updatePoolLimit() {
        texture?.setDirectPlaneAttached(plane?.window != nil)
    }

    func planeMoved(_ view: GuestPlane) {
        guard plane === view else { return }
        updatePoolLimit()
        if view.window != nil { _ = refresh() }
    }

    func create(withFrame frame: CGRect, viewIdentifier viewId: Int64,
                arguments args: Any?) -> FlutterPlatformView {
        let next = GuestPlane(frame: frame)
        next.owner = self
        plane = next
        return next
    }

    func refresh() -> Bool {
        guard let plane, plane.window != nil, let buffer = texture?.copyPixelBuffer()?.takeRetainedValue()
            else { return false }
        switch plane.submit(buffer) {
        case .submitted:
            return true
        case .deferred:
            return false
        case .failed:
            self.plane = nil
            fallback?()
            return false
        }
    }
}

@MainActor
final class GuestPlane: UIView, @preconcurrency FlutterPlatformView {
    enum Submission {
        case submitted, deferred, failed
    }

    weak var owner: GuestPlaneFactory?
    override class var layerClass: AnyClass { AVSampleBufferDisplayLayer.self }
    private var surface: AVSampleBufferDisplayLayer { layer as! AVSampleBufferDisplayLayer }
    private var renderer: AVQueuedSampleBufferRendering {
        if #available(iOS 17, *) { return surface.sampleBufferRenderer }
        return surface
    }
    private var failed: Bool {
        if #available(iOS 17, *) { return surface.sampleBufferRenderer.status == .failed }
        return surface.status == .failed
    }
    private var requiresFlush: Bool {
        if #available(iOS 17, *) { return surface.sampleBufferRenderer.requiresFlushToResumeDecoding }
        return surface.requiresFlushToResumeDecoding
    }
    private var format: CMVideoFormatDescription?
    private var waitingForData = false

    override init(frame: CGRect) {
        super.init(frame: frame)
        isUserInteractionEnabled = false
        isOpaque = true
        surface.videoGravity = .resize
        surface.magnificationFilter = .nearest
        surface.minificationFilter = .nearest
    }
    required init?(coder: NSCoder) { nil }
    func view() -> UIView { self }
    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window == nil {
            stop()
        }
        owner?.planeMoved(self)
    }

    private func cancelRequest() {
        guard waitingForData else { return }
        waitingForData = false
        renderer.stopRequestingMediaData()
    }

    func stop() {
        cancelRequest()
        if #available(iOS 17, *) {
            surface.sampleBufferRenderer.flush(removingDisplayedImage: true, completionHandler: nil)
        } else {
            surface.flushAndRemoveImage()
        }
    }

    // Backpressure may coincide with a final guest frame. Wait for readiness
    // once, then fetch the current front buffer rather than retaining a frame.
    private func requestRefresh() {
        guard !waitingForData else { return }
        waitingForData = true
        renderer.requestMediaDataWhenReady(on: .main) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.waitingForData else { return }
                // A queued notification may outlive a change in readiness.
                // Leave the existing request armed instead of registering it again.
                guard self.renderer.isReadyForMoreMediaData || self.failed || self.requiresFlush else { return }
                self.cancelRequest()
                if self.window != nil && self.owner?.plane === self {
                    _ = self.owner?.refresh()
                }
            }
        }
    }

    func submit(_ image: CVPixelBuffer) -> Submission {
        if requiresFlush {
            if UIApplication.shared.applicationState == .background { return .deferred }
            cancelRequest()
            renderer.flush()
        }
        guard !failed else { return .failed }
        guard renderer.isReadyForMoreMediaData else {
            requestRefresh()
            return .deferred
        }
        cancelRequest()

        if format == nil || !CMVideoFormatDescriptionMatchesImageBuffer(format!, imageBuffer: image) {
            guard CMVideoFormatDescriptionCreateForImageBuffer(allocator: nil, imageBuffer: image,
                formatDescriptionOut: &format) == noErr else { return .failed }
        }
        guard let format else { return .failed }
        var sample: CMSampleBuffer?
        var timing = CMSampleTimingInfo(duration: .invalid, presentationTimeStamp: .zero, decodeTimeStamp: .invalid)
        guard CMSampleBufferCreateReadyWithImageBuffer(allocator: nil, imageBuffer: image,
            formatDescription: format, sampleTiming: &timing, sampleBufferOut: &sample) == noErr,
            let sample else { return .failed }
        sample.sampleAttachments[0][.displayImmediately] = true
        renderer.enqueue(sample)
        return failed ? .failed : .submitted
    }
}

/// Only the Windows thread fills the pool. Flutter may retain a presented
/// IOSurface across several raster frames and must never see mutable guest RAM.
final class ScreenTexture: NSObject, FlutterTexture, @unchecked Sendable {
    private let mutex = NSLock()
    private var front: CVPixelBuffer?
    private var pool: CVPixelBufferPool?
    private var extent = CGSize.zero
    private var directPlaneAttached = false
    private var previousAllocationThreshold = 3
    private let allocationThresholdOverride: Int? = {
        #if NEO98_DEVICE_TESTING
        if let value = ProcessInfo.processInfo.environment["NEO98_PLANE_POOL"],
           let threshold = Int(value), (3...6).contains(threshold) {
            return threshold
        }
        #endif
        return nil
    }()

    func setDirectPlaneAttached(_ attached: Bool) {
        mutex.lock()
        directPlaneAttached = attached
        mutex.unlock()
    }

    private var allocationThreshold: Int {
        if let allocationThresholdOverride { return allocationThresholdOverride }
        mutex.lock()
        defer { mutex.unlock() }
        return directPlaneAttached ? 5 : 3
    }

    func copyPixelBuffer() -> Unmanaged<CVPixelBuffer>? {
        mutex.lock()
        defer { mutex.unlock() }
        guard let front else { return nil }
        return Unmanaged.passRetained(front)
    }

    #if NEO98_DEVICE_TESTING
    private var path = "pending"
    private var poolMisses = 0
    var poolMissCount: Int {
        mutex.lock()
        defer { mutex.unlock() }
        return poolMisses
    }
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
            // Let CoreVideo age out unused surfaces after one second of idleness.
            let poolAttributes = [
                kCVPixelBufferPoolMinimumBufferCountKey as String: 0,
                kCVPixelBufferPoolMaximumBufferAgeKey as String: 1.0
            ] as CFDictionary
            guard CVPixelBufferPoolCreate(nil, poolAttributes, attributes as CFDictionary, &pool) == kCVReturnSuccess
            else { return deliver(.retry) }
            extent = size
        }
        let threshold = allocationThreshold
        if threshold < previousAllocationThreshold, let pool {
            CVPixelBufferPoolFlush(pool, .excessBuffers)
        }
        previousAllocationThreshold = threshold
        let limit = [kCVPixelBufferPoolAllocationThresholdKey as String: threshold] as CFDictionary
        var next: CVPixelBuffer?
        guard let pool, CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(nil, pool, limit, &next) == kCVReturnSuccess,
              let next else {
            #if NEO98_DEVICE_TESTING
            mutex.lock()
            poolMisses += 1
            mutex.unlock()
            #endif
            return deliver(.retry)
        }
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
