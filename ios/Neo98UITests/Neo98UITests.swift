// SPDX-License-Identifier: GPL-2.0-or-later
import XCTest
import UIKit
import Network

// Run on a dedicated simulator with a freshly imported simplified Chinese
// Win98 SE system. Tests use actual iOS gestures against Windows controls.
final class Neo98UITests: XCTestCase {
    private let app = XCUIApplication()
    private func element(_ name: String) -> XCUIElement {
        app.descendants(matching: .any).matching(identifier: name).firstMatch
    }
    private var display: XCUIElement { element("desktop.screen") }

    override func setUp() {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .landscapeLeft
        app.launchArguments = ["--test-inspect"]
    }

    private func capture(_ name: String) {
        let screenshot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        screenshot.name = name
        screenshot.lifetime = .keepAlways
        add(screenshot)
    }

    private func wait(_ element: XCUIElement, for description: String, timeout: TimeInterval = 20,
                      condition: @escaping (XCUIElement) -> Bool) {
        let ready = NSPredicate { object, _ in
            guard let item = object as? XCUIElement else { return false }
            return item.exists && condition(item)
        }
        let expectation = XCTNSPredicateExpectation(predicate: ready, object: element)
        if XCTWaiter.wait(for: [expectation], timeout: timeout) != .completed {
            capture("Failure")
            print(app.debugDescription)
            XCTFail("Expected \(description), found \(element.exists ? String(describing: element.value) : "missing")")
        }
    }

    private func waitForWindow(_ name: String, text: String? = nil, settle: TimeInterval = 0) {
        var since: Date?
        wait(display, for: "\(name) \(text ?? "")", timeout: 45) { item in
            guard let value = item.value as? String, value.hasPrefix(name + "|"),
                  text.map({ value.hasSuffix("|" + $0) }) ?? true else {
                since = nil
                return false
            }
            if since == nil { since = Date() }
            return Date().timeIntervalSince(since!) >= settle
        }
    }

    private func openProgram(_ identifier: String, group: String? = nil, beforeTap: (() -> Void)? = nil) {
        let menu = element("desktop.programs")
        wait(menu, for: "program menu", timeout: 45) { $0.isEnabled && $0.isHittable }
        menu.tap()
        if let group {
            let submenu = element("desktop." + group)
            XCTAssertTrue(submenu.waitForExistence(timeout: 8), app.debugDescription)
            submenu.tap()
        }
        let program = element(identifier)
        if !program.waitForExistence(timeout: 8) {
            capture("MissingMenuItem")
            XCTFail("Missing program \(identifier)\n\(app.debugDescription)")
            return
        }
        beforeTap?()
        program.tap()
    }

    private func point(_ x: CGFloat, _ y: CGFloat) -> XCUICoordinate {
        display.coordinate(withNormalizedOffset: CGVector(dx: x / 800, dy: y / 600))
    }

    private func launchDesktop(disposable: Bool = false, touchscreen: Bool = false) {
        app.launchArguments = ["--test-inspect", "--test-classic", "--test-start"]
        if disposable { app.launchArguments.append("--test-copy") }
        if touchscreen { app.launchArguments.append("--test-touchscreen") }
        app.launch()
        waitForWindow("Progman")
    }

    private func keyboard() {
        element("desktop.keyboard").tap()
        waitForKeyboardToolbar()
    }

    private func waitForKeyboardToolbar() {
        // The iPad keyboard animates in after the Flutter toolbar. The
        // first frame can be empty or at the previous position. On iPadOS
        // 18 querying isHittable during that transition can fail the test.
        let bounds = app.frame
        var lastFrame = CGRect.null
        var since = 0.0
        wait(element("Esc"), for: "stable keyboard toolbar", timeout: 15) { key in
            let frame = key.frame
            guard !frame.isEmpty, bounds.contains(frame) else {
                lastFrame = .null
                return false
            }
            let now = ProcessInfo.processInfo.systemUptime
            if frame != lastFrame {
                lastFrame = frame
                since = now
                return false
            }
            return now - since >= 0.35 && key.isHittable
        }
    }

    private func latch(_ name: String) {
        let modifier = element(name)
        modifier.tap()
        wait(modifier, for: "\(name) active", timeout: 5) { $0.isSelected }
    }

    func testHeldToolbarButtons() {
        launchDesktop()
        wait(element("desktop.keyboard"), for: "keyboard button", timeout: 45) { $0.isEnabled }
        for duration in [0.8, 0.15, 0.6] {
            element("desktop.keyboard").press(forDuration: duration)
            waitForKeyboardToolbar()
            element("desktop.keyboard").tap()
            XCTAssertTrue(element("Esc").waitForNonExistence(timeout: 5))
        }
        element("desktop.programs").press(forDuration: 0.8)
        let calc = element("desktop.calc")
        wait(calc, for: "program list after holding button", timeout: 5) { $0.isHittable }
        calc.tap()
        waitForWindow("SciCalc", text: "0.")
    }

    // The 10th generation and A16 test devices have a 2360 x 1640 panel.
    private func halfWidthDesktop(disposable: Bool = false) {
        app.launchArguments = ["--test-inspect", "--test-50", "--test-start"]
        if disposable { app.launchArguments.append("--test-copy") }
        app.launch()
        waitForWindow("Progman", settle: 1)
        XCUIDevice.shared.orientation = .portrait
        wait(display, for: "820 by 615 guest mode") { $0.label.contains("820 × 615") }
        wait(element("desktop.trackpad"), for: "portrait trackpad") { $0.isHittable }
        XCTAssertEqual(display.frame.width, app.frame.width, accuracy: 2)
        XCTAssertEqual(display.frame.height, display.frame.width * 0.75, accuracy: 2)
    }

    func testAdaptivePortrait() {
        halfWidthDesktop(disposable: true)
        capture("PortraitHalf")
        openProgram("desktop.notepad")
        waitForWindow("Notepad")
        for key in [78, 57, 56] { element("desktop.key.\(key)").tap() }
        waitForWindow("Notepad", text: "n98")
        XCUIDevice.shared.orientation = .landscapeLeft
        wait(display, for: "1180 by 820 landscape") { $0.label.contains("1180 × 820") }
        waitForWindow("Notepad", text: "n98")
        capture("LandscapeHalf")
        XCUIDevice.shared.orientation = .portrait
        wait(display, for: "portrait again") { $0.label.contains("820 × 615") }
        waitForWindow("Notepad", text: "n98")
    }

    private func landscapeWithPointer() {
        app.launchEnvironment["NEO98_TEST_GEOMETRY"] = "1"
        app.launchArguments = ["--test-inspect", "--test-50", "--test-start", "--test-copy"]
        app.launch()
        wait(display, for: "visible pointer before the first tap", timeout: 45) { item in
            guard let value = item.value as? String else { return false }
            return item.label.contains("1180 × 820") && value.hasPrefix("Progman|") &&
                   value.contains("|590|410|visible|")
        }
        capture("BeforeFirstTouch")
    }

    private func verifyMaximized(_ width: Int, _ height: Int, title: String, shot: String) {
        wait(display, for: "maximized \(title) in the \(width) × \(height) work area", timeout: 35) { item in
            guard item.label.contains("\(width) × \(height)"), let value = item.value as? String,
                  value.contains(title) else { return false }
            let f = value.components(separatedBy: "|")
            guard f.count >= 12, f[7] == "max", let x = Int(f[1]), let y = Int(f[2]),
                  let right = Int(f[3]), let bottom = Int(f[4]),
                  let workWidth = Int(f[5]), let workHeight = Int(f[6]) else { return false }
            // The classic sizing border sits outside the work area. The
            // title buttons, client area and taskbar must remain on screen.
            return workWidth == width && workHeight == height - 28 &&
                   (-8...0).contains(x) && (-8...0).contains(y) &&
                   right + x == workWidth && bottom + y == workHeight
        }
        capture(shot)
    }

    private func maximizeIfNeeded() {
        guard let value = display.value as? String else { return XCTFail("Window unavailable") }
        let f = value.components(separatedBy: "|")
        guard f.count >= 12, let x = Int(f[1]), let y = Int(f[2]) else { return XCTFail(value) }
        if f[7] == "normal" {
            display.coordinate(withNormalizedOffset: CGVector(dx: CGFloat(x + 90) / 1180,
                                                               dy: CGFloat(y + 12) / 820)).doubleTap()
        }
    }

    func testMaximizedRotation() {
        landscapeWithPointer()
        openProgram("desktop.notepad")
        waitForWindow("Notepad", settle: 1)
        maximizeIfNeeded()
        verifyMaximized(1180, 820, title: "Notepad|", shot: "MaximizedLandscape")
        XCUIDevice.shared.orientation = .portrait
        verifyMaximized(820, 615, title: "Notepad|", shot: "MaximizedPortrait")
        for key in [78, 57, 56] { element("desktop.key.\(key)").tap() }
        waitForWindow("Notepad", text: "n98")
        XCUIDevice.shared.orientation = .landscapeLeft
        verifyMaximized(1180, 820, title: "|n98", shot: "MaximizedAgain")
        // Restore via the actual Win98 title bar.
        display.coordinate(withNormalizedOffset: CGVector(dx: 0.3, dy: 8 / 820.0)).doubleTap()
        wait(display, for: "restored window with the same document") { item in
            guard let value = item.value as? String else { return false }
            return value.contains("|normal|") && value.hasSuffix("|n98")
        }
        capture("RestoredNotepad")
    }

    private func waitForRetroZillaHome() {
        // Older test drives may have been terminated while a browser was
        // still open. Do not reload old URLs in the temporary test system.
        wait(display, for: "browser startup", timeout: 100) { item in
            guard let value = item.value as? String else { return false }
            return value.contains("RetroZilla Home") ||
                (value.hasPrefix("#32770|") && value.hasSuffix("|Session Manager"))
        }
        if (display.value as? String)?.hasSuffix("|Session Manager") == true {
            XCTAssertTrue(app.launchArguments.contains("--test-copy"))
            capture("RetroZillaSessionPrompt")
            keyboard()
            element("Esc").tap()
            element("desktop.keyboard").tap()
        }
        // The title and toolbar appear well before the about:home document
        // is drawn. Check the orange/red logo in the displayed guest frame.
        wait(display, for: "painted RetroZilla home page", timeout: 140) { item in
            guard (item.value as? String)?.contains("RetroZilla Home") == true else { return false }
            let screen = item.screenshot().image
            var rgba = [UInt8](repeating: 0, count: 96 * 64 * 4)
            return rgba.withUnsafeMutableBytes { data in
                guard let context = CGContext(data: data.baseAddress, width: 96, height: 64,
                        bitsPerComponent: 8, bytesPerRow: 96 * 4, space: CGColorSpaceCreateDeviceRGB(),
                        bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
                UIGraphicsPushContext(context)
                screen.draw(in: CGRect(x: 0, y: 0, width: 96, height: 64))
                UIGraphicsPopContext()
                var colored = 0
                for y in 12..<52 {
                    for x in 32..<64 {
                        let i = (y * 96 + x) * 4
                        if data[i] > 180 && data[i+1] < 190 && data[i+2] < 80 { colored += 1 }
                    }
                }
                return colored > 20
            }
        }
    }

    private func navigate(_ url: String, ie: Bool = false) {
        keyboard()
        // A full-width colon turns a URL into a search in IE. Use the
        // existing ASCII punctuation button for test URLs on any keyboard.
        if !element("半角").isSelected { latch("半角") }
        let modifier = ie ? "Alt" : "Ctrl"
        latch(modifier)
        app.typeText(ie ? "d" : "l")
        wait(element(modifier), for: "address shortcut consumed", timeout: 10) { !$0.isSelected }
        capture("BrowserAddressSelected")
        app.typeText(url)
        capture("BrowserAddressEntered")
        element("↵").tap()
        element("desktop.keyboard").tap()
    }

    func testRetroZillaNetworkAndRotation() throws {
        try verifyBrowserNetwork(ie: false)
    }

    func testInternetExplorerNetworkAndRotation() throws {
        try verifyBrowserNetwork(ie: true)
    }

    private func stopDefaultNavigation() {
        // A historical IE start page can redirect to HTTPS and put an
        // informational security dialog in front of IEFrame. Cancel the
        // navigation on this disposable copy. Never accept a certificate
        // prompt, dismiss an unrelated dialog, or edit security settings.
        wait(display, for: "IE window or HTTPS navigation notice", timeout: 75) { item in
            guard let value = item.value as? String else { return false }
            return value.hasPrefix("IEFrame|") ||
                (value.hasPrefix("#32770|") && value.hasSuffix("|安全警报"))
        }
        keyboard()
        for _ in 0..<3 {
            guard let value = display.value as? String else { break }
            let window = value.hasPrefix("IEFrame|")
            if !window && !(value.hasPrefix("#32770|") && value.hasSuffix("|安全警报")) { break }
            if !window { capture("InternetExplorerStartNotice") }
            element("Esc").tap()
            if window && (display.value as? String)?.hasPrefix("IEFrame|") == true { break }
        }
        element("desktop.keyboard").tap()
        waitForWindow("IEFrame", settle: 2)
    }

    private func verifyBrowserNetwork(ie: Bool) throws {
        // Let the real browser resolve localhost, connect and parse a page.
        // Bind only a loopback address on an OS-assigned, temporary port.
        let parameters = NWParameters.tcp
        parameters.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .any)
        let server = try NWListener(using: parameters)
        defer { server.cancel() }
        let listening = expectation(description: "HTTP listener ready")
        let received = expectation(description: "guest HTTP request")
        let page = "Neo98 Online " + UUID().uuidString.prefix(6)
        let body = "<html><head><title>\(page)</title></head><body><h1>\(page)</h1>" +
            "<p>Windows 98 HTTP test</p><hr><p align=right>Right edge</p>" +
            String(repeating: "<br>", count: 55) + "<p>End of page</p></body></html>"
        let response = Data(("HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nContent-Length: \(body.utf8.count)\r\n" +
                             "Cache-Control: no-store\r\nConnection: close\r\n\r\n" + body).utf8)
        let queue = DispatchQueue(label: "Neo98UITests.loopback")
        server.stateUpdateHandler = { if case .ready = $0 { listening.fulfill() } }
        server.newConnectionHandler = { client in
            client.start(queue: queue)
            client.receive(minimumIncompleteLength: 14, maximumLength: 8192) { data, _, _, _ in
                if let data, String(decoding: data, as: UTF8.self).hasPrefix("GET / HTTP/") {
                    received.fulfill()
                }
                client.send(content: response, completion: .contentProcessed { _ in client.cancel() })
            }
        }
        server.start(queue: queue)
        wait(for: [listening], timeout: 6)
        let port = try XCTUnwrap(server.port)
        landscapeWithPointer()
        var started = 0.0
        let browser = ie ? "IE" : "RetroZilla"
        openProgram(ie ? "desktop.ie" : "desktop.retrozilla", group: "web") {
            started = ProcessInfo.processInfo.systemUptime
        }
        if ie {
            stopDefaultNavigation()
        } else {
            waitForRetroZillaHome()
        }
        print("\(browser) home after tap: \(ProcessInfo.processInfo.systemUptime - started)s")
        maximizeIfNeeded()
        verifyMaximized(1180, 820, title: ie ? "IEFrame|" : "RetroZilla Home", shot: browser + "Home")
        navigate("http://localhost:\(port.rawValue)/", ie: ie)
        wait(for: [received], timeout: 45)
        wait(display, for: "new page title", timeout: 35) { ($0.value as? String)?.contains(page) == true }
        print("\(browser) loaded HTTP with input: \(ProcessInfo.processInfo.systemUptime - started)s")
        verifyMaximized(1180, 820, title: page, shot: browser + "OnlineLandscape")
        XCUIDevice.shared.orientation = .portrait
        verifyMaximized(820, 615, title: page, shot: browser + "OnlinePortrait")
        XCUIDevice.shared.orientation = .landscapeLeft
        verifyMaximized(1180, 820, title: page, shot: browser + "OnlineLandscapeAgain")
        if ProcessInfo.processInfo.environment["NEO98_TEST_PUBLIC_HTTP"] == "1" {
            navigate("http://example.com/", ie: ie)
            var since: Date?
            wait(display, for: "public web page", timeout: 65) { item in
                guard (item.value as? String)?.contains("Example Domain") == true else {
                    since = nil
                    return false
                }
                if since == nil { since = Date() }
                return Date().timeIntervalSince(since!) >= 2
            }
            capture(browser + "PublicHTTP")
        }
        XCUIDevice.shared.orientation = .portrait
        verifyMaximized(820, 615, title: ie ? "IEFrame|" : "RetroZilla", shot: browser + "OnlinePortraitAgain")
        display.coordinate(withNormalizedOffset: CGVector(dx: 809 / 820.0, dy: 9 / 615.0)).tap()
        waitForWindow("Progman", settle: 1)
        capture(browser + "Closed")
    }

    private func shutdownDialog() {
        point(525, 300).tap()
        element("desktop.key.18").tap()
        element("desktop.key.115").tap()
        waitForWindow("#32770", settle: 0.7)
        // Explorer remembers the last action, including a DOS reboot.
        // Start every keyboard sequence on the first radio button in this
        // 820 x 615 fixture, independent of the installed system's history.
        let fields = (display.value as? String)?.components(separatedBy: "|") ?? []
        guard fields.count >= 3, let x = Double(fields[1]), let y = Double(fields[2]) else {
            return XCTFail("Missing shutdown dialog position")
        }
        display.coordinate(withNormalizedOffset: CGVector(dx: (x + 67) / 820, dy: (y + 65) / 615)).tap()
    }

    func testPowerOnAfterShutdown() {
        halfWidthDesktop(disposable: true)
        shutdownDialog()
        capture("ShutdownDialog")
        element("desktop.key.13").tap()
        let power = element("desktop.power")
        wait(power, for: "power on after shutdown", timeout: 30) { $0.isHittable }
        capture("PoweredOff")
        power.tap()
        waitForWindow("Progman", settle: 2)
        wait(display, for: "restored desktop size") { $0.label.contains("820 × 615") }
        openProgram("desktop.calc")
        waitForWindow("SciCalc", text: "0.")
        capture("PoweredOn")
    }

    func testPowerFromLibrary() {
        app.launchArguments.append("--test-copy")
        app.launch()
        let select = element("library.resolution")
        let start = element("library.start")
        wait(select, for: "resolution selector") { $0.isHittable }
        select.tap()
        element("mode.half").tap()
        start.tap()
        waitForWindow("Progman", settle: 2)
        XCUIDevice.shared.orientation = .portrait
        wait(display, for: "portrait desktop") { $0.label.contains("820 × 615") }
        shutdownDialog()
        element("desktop.key.13").tap()
        wait(element("desktop.power"), for: "power after shutdown", timeout: 30) { $0.isHittable }
        element("desktop.library").tap()
        // Flutter publishes the identifier on a semantics container and
        // the localized action on the button at the same position.
        let power = app.buttons["开机"].firstMatch
        wait(power, for: "power on in library") { $0.isEnabled && $0.isHittable }
        capture("LibraryOff")
        select.tap()
        element("mode.classic").tap()
        power.tap()
        waitForWindow("Progman", settle: 2)
        XCTAssertTrue(display.label.contains("800 × 600"))
        capture("LibraryOn")
    }

    func testRestartFromWindows() {
        halfWidthDesktop(disposable: true)
        shutdownDialog()
        // Select the second radio button in Windows' shutdown dialog.
        element("desktop.key.40").tap()
        capture("RestartChoice")
        element("desktop.key.13").tap()
        waitForWindow("Progman", settle: 4)
        XCTAssertFalse(element("desktop.power").exists)
        openProgram("desktop.calc")
        waitForWindow("SciCalc", text: "0.")
        capture("Restarted")
    }

    func testRestartInDosMode() {
        halfWidthDesktop(disposable: true)
        shutdownDialog()
        // Third radio button in the Win98 SE shutdown dialog.
        for _ in 0..<2 { element("desktop.key.40").tap() }
        capture("RestartInDosChoice")
        element("desktop.key.13").tap()
        wait(display, for: "standalone DOS prompt", timeout: 35) { item in
            guard let value = item.value as? String else { return false }
            return (value.hasPrefix("tty|") || value.hasPrefix("ttyGrab|")) && value.hasSuffix("|MS-DOS mode")
        }
        for key in [86, 69, 82, 13] { element("desktop.key.\(key)").tap() }
        capture("RestartInDosPrompt")
        for key in [69, 88, 73, 84, 13] { element("desktop.key.\(key)").tap() }
        waitForWindow("Progman", settle: 2)
        wait(display, for: "return to portrait desktop") { $0.label.contains("820 × 615") }
        capture("AfterRestartInDos")
    }

    // Without a PIF Windows keeps the final text in a "Finished" DOS window.
    private func closeReport(_ name: String) {
        element("desktop.key.13").tap()
        waitForWindow("tty", text: "Finished - " + name)
        // WINOLDAP routes Alt+F4 to DOS. Tap the close button of this
        // installation's 80-column, 7-pixel-wide character window instead.
        let fields = (display.value as? String)?.components(separatedBy: "|") ?? []
        guard fields.count == 4, let x = Double(fields[1]), let y = Double(fields[2]) else {
            return XCTFail("Missing DOS window position")
        }
        display.coordinate(withNormalizedOffset: CGVector(dx: (x + 558) / 820, dy: (y + 12) / 615)).tap()
        waitForWindow("Progman")
    }

    // Use the optional checks installed by prepare_ipad.py --checks.
    func testGuestChecks() {
        halfWidthDesktop(disposable: true)
        openProgram("desktop.cpu", group: "checks")
        waitForWindow("#32770", text: "Neo98 x86", settle: 1)
        capture("GuestCPU")
        element("desktop.key.13").tap()
        waitForWindow("Progman")
        openProgram("desktop.check", group: "checks")
        waitForWindow("tty", text: "DOS", settle: 2)
        capture("GuestChecks")
        closeReport("CHECK")
    }

    func testDosReportsAndGuide() {
        halfWidthDesktop(disposable: true)
        for (id, name) in [("memory", "MEMORY"), ("gameFiles", "GAMES")] {
            openProgram("desktop." + id, group: "checks")
            waitForWindow("tty", text: "DOS", settle: 2)
            capture(id)
            closeReport(name)
        }
        openProgram("desktop.guide", group: "checks")
        wait(display, for: "Chinese guide in Notepad", timeout: 30) { item in
            guard let value = item.value as? String else { return false }
            return value.hasPrefix("Notepad|") && value.contains("系统测试")
        }
        capture("Guide")
    }

    func testRotateDuringDirect3D() {
        halfWidthDesktop(disposable: true)
        openProgram("desktop.demo3d", group: "checks")
        waitForWindow("NEO98Demo3D", settle: 2)
        wait(display, for: "exclusive mode") { $0.label.contains("640 × 480") }
        capture("Direct3DPortrait")
        XCUIDevice.shared.orientation = .landscapeLeft
        waitForWindow("NEO98Demo3D", settle: 1)
        XCTAssertTrue(display.label.contains("640 × 480"))
        capture("Direct3DLandscape")
        keyboard()
        element("Esc").tap()
        element("desktop.keyboard").tap()
        wait(display, for: "new desktop mode after the game") { $0.label.contains("1180 × 820") }
        openProgram("desktop.calc")
        waitForWindow("SciCalc")
        capture("AfterDirect3D")
    }

    func testMarkLaunch() {
        launchDesktop()
        openProgram("desktop.3dmark")
        wait(display, for: "3DMark2000 window", timeout: 75) { item in
            guard let window = item.value as? String else { return false }
            return window.localizedCaseInsensitiveContains("3DMark") && !window.hasPrefix("Progman|")
        }
        capture("MarkLaunch")
    }

    func testPortraitInput() {
        launchDesktop(disposable: true)
        XCUIDevice.shared.orientation = .portrait
        let pad = element("desktop.trackpad")
        let left = element("desktop.mouse1"), right = element("desktop.mouse2")
        wait(pad, for: "portrait trackpad") { $0.isHittable }
        waitForWindow("Progman", settle: 4)
        XCTAssertLessThan(display.frame.minY, 50)
        XCTAssertLessThanOrEqual(display.frame.maxY, element("desktop.programs").frame.minY)
        XCTAssertLessThan(element("desktop.key.13").frame.maxX, pad.frame.minX)
        XCTAssertLessThan(left.frame.midX, right.frame.midX)
        capture("PortraitDesktop")
        point(450, 280).tap()
        let from = pad.coordinate(withNormalizedOffset: CGVector(dx: 0.4, dy: 0.4))
        from.press(forDuration: 0.1, thenDragTo: from.withOffset(CGVector(dx: 25, dy: 15)))
        right.tap()
        waitForWindow("#32768", settle: 0.3)
        capture("PortraitMouse")
        element("desktop.key.27").tap()
        waitForWindow("Progman")
        openProgram("desktop.notepad")
        waitForWindow("Notepad", text: "")
        for key in [16, 78, 69, 79, 57, 56, 16, 186, 220] {
            element("desktop.key.\(key)").tap()
        }
        waitForWindow("Notepad", text: "Neo98:\\")
        capture("PortraitKeys")
        XCUIDevice.shared.orientation = .landscapeLeft
        waitForWindow("Notepad", text: "Neo98:\\")
        XCTAssertTrue(pad.waitForNonExistence(timeout: 5))
    }

    func testPortraitDos() {
        launchDesktop()
        XCUIDevice.shared.orientation = .portrait
        wait(element("desktop.trackpad"), for: "portrait keyboard") { $0.isHittable }
        openProgram("desktop.dos")
        waitForWindow("tty", text: "DOS")
        for key in [86, 69, 82, 13] { element("desktop.key.\(key)").tap() }
        waitForWindow("tty", text: "DOS", settle: 1)
        capture("PortraitDOS")
        for key in [69, 88, 73, 84, 13] { element("desktop.key.\(key)").tap() }
        waitForWindow("Progman")
    }

    func testDosChineseDirectory() {
        if let font = ProcessInfo.processInfo.environment["NEO98_DOS_FONT"] {
            app.launchEnvironment["NEO98_DOS_FONT"] = font
        }
        func keys(_ codes: [Int]) {
            for code in codes { element("desktop.key.\(code)").tap() }
        }
        func directories(_ mode: String, shot: String) {
            func waitForPrompt() {
                var since: Date?
                wait(display, for: mode, timeout: 35) { item in
                    guard let value = item.value as? String,
                          value.hasPrefix("tty|") || value.hasPrefix("ttyGrab|"),
                          value.hasSuffix("|" + mode) else {
                        since = nil
                        return false
                    }
                    if since == nil { since = Date() }
                    return Date().timeIntervalSince(since!) >= 1
                }
            }
            waitForPrompt()
            keys([67, 68, 32, 220, 87, 73, 78, 68, 79, 87, 83, 13]) // CD \WINDOWS
            // Shift+8 types * on the portrait keyboard. Capture each listing
            // separately so a long second result cannot scroll off the first.
            for ext in ["PIF", "BMP"] {
                keys([68, 73, 82, 32, 16, 56, 190] + ext.utf8.map { Int($0) } + [13])
                waitForPrompt()
                capture(shot + "-" + ext)
            }
            keys([69, 88, 73, 84, 13]) // EXIT
            waitForWindow("Progman", settle: 2)
        }

        halfWidthDesktop(disposable: true)
        openProgram("desktop.dos")
        directories("DOS", shot: "ChineseDosWindow")
        shutdownDialog()
        keys([40, 40, 13]) // Third radio button, restart in MS-DOS mode.
        directories("MS-DOS mode", shot: "ChineseDosStandalone")
        wait(display, for: "return to portrait desktop") { $0.label.contains("820 × 615") }
    }

    func testDos() {
        launchDesktop()
        openProgram("desktop.dos")
        waitForWindow("tty", text: "DOS")
        keyboard()
        // Keep each redirection inside an unused DOS 8.3 filename.
        let stem = "d" + String(UUID().uuidString.prefix(3)).lowercased()
        print("DOS fixture \(stem)")
        app.typeText("ver\n")
        app.typeText("dir /a c:\\command.com>c:\\\(stem)dir.txt\n")
        app.typeText("dir c:\\windows\\calc.exe>>c:\\\(stem)dir.txt\n")
        app.typeText("attrib c:\\command.com>c:\\\(stem)attr.txt\n")
        app.typeText("type c:\\\(stem)dir.txt\n")
        app.typeText("mem>c:\\\(stem)mem.txt\n")
        app.typeText("echo neo98-ipad>c:\\\(stem)dos.txt\n")
        app.typeText("type c:\\\(stem)dos.txt\n")
        app.typeText("ver>c:\\\(stem)ver.txt\n")
        element("desktop.keyboard").tap()
        waitForWindow("tty", text: "DOS")
        capture("DOS")
        keyboard()
        app.typeText("type c:\\\(stem)mem.txt\n")
        element("desktop.keyboard").tap()
        waitForWindow("tty", text: "DOS")
        capture("Memory")
        keyboard()
        app.typeText("exit\n")
        waitForWindow("Progman")
        element("desktop.keyboard").tap()
        capture("AfterDOS")
        element("desktop.pause").tap()
        XCTAssertTrue(element("继续运行").waitForExistence(timeout: 5))
    }

    func testAccessories() {
        launchDesktop()
        openProgram("desktop.paint")
        waitForWindow("MSPaintApp")
        point(154, 182).press(forDuration: 0.1, thenDragTo: point(355, 290))
        capture("Paint")
        openProgram("desktop.wordpad")
        waitForWindow("WordPadClass")
        keyboard()
        app.typeText("iPad 简体中文")
        element("desktop.keyboard").tap()
        waitForWindow("WordPadClass")
        capture("WordPad")
    }

    func testMines() throws {
        launchDesktop(touchscreen: true)
        openProgram("desktop.mines", group: "games")
        wait(display, for: "Minesweeper") { item in
            guard let title = item.value as? String else { return false }
            return title.hasSuffix("|扫雷") || title.lowercased().contains("minesweeper")
        }
        capture("Mines")
        // Flagging a cell must update the mine counter, not just move the
        // cursor. Read the counter from the actual iOS texture presentation.
        let fields = try XCTUnwrap(display.value as? String).components(separatedBy: "|")
        XCTAssertFalse(fields[0].contains("\u{fffd}"))
        let x = CGFloat(try XCTUnwrap(Int(fields[1])))
        let y = CGFloat(try XCTUnwrap(Int(fields[2])))
        func counter(_ offset: CGFloat) -> Data {
            // UIImage.draw respects the orientation metadata of iPad captures.
            let screen = display.screenshot().image
            return UIGraphicsImageRenderer(size: CGSize(width: 39, height: 23)).pngData { _ in
                screen.draw(in: CGRect(x: -x - offset, y: -y - 57, width: 800, height: 600))
            }
        }
        let before = counter(20)
        point(x + 22, y + 104).press(forDuration: 0.8)
        wait(display, for: "updated flag counter", timeout: 5) { _ in counter(20) != before }
        let timer = counter(98)
        point(x + 86, y + 168).tap()
        wait(display, for: "game clock running", timeout: 6) { _ in counter(98) != timer }
        capture("MinesPlaying")
    }

    // These are launch checks. Leave any first-run setup to the user.
    private func checkProgram(_ id: String, group: String, names: [String],
                              timeout: TimeInterval = 45, settle: TimeInterval = 2) {
        launchDesktop()
        openProgram("desktop." + id, group: group)
        var stableSince: Date?
        var previous = ""
        wait(display, for: id + " window", timeout: timeout) { item in
            guard let value = item.value as? String,
                  names.contains(where: { value.localizedCaseInsensitiveContains($0) }) else {
                stableSince = nil
                return false
            }
            if stableSince == nil || value != previous {
                stableSince = Date()
                previous = value
                return false
            }
            return Date().timeIntervalSince(stableSince!) >= settle
        }
        capture(id)
    }

    func testSolitaire() {
        checkProgram("sol", group: "games", names: ["纸牌", "Solitaire"])
    }

    func testFreeCell() {
        checkProgram("freecell", group: "games", names: ["空当接龙", "FreeCell"])
        keyboard()
        element("F2").tap()
        element("desktop.keyboard").tap()
        wait(display, for: "FreeCell game") { item in
            guard let text = item.value as? String else { return false }
            return text.contains("空当接龙") || text.lowercased().contains("freecell")
        }
        capture("FreeCellGame")
    }

    func testHearts() {
        checkProgram("hearts", group: "games", names: ["红心", "Hearts"])
    }

    func testInternetExplorer() {
        launchDesktop(disposable: true)
        openProgram("desktop.ie", group: "web")
        stopDefaultNavigation()
        navigate("about:blank", ie: true)
        waitForWindow("IEFrame", settle: 10)
        capture("ie")
        XCTAssertTrue((display.value as? String)?.contains("|about:blank") == true,
                      "IE must open the local blank page, not a search for its address")
    }

    func testRetroZilla() {
        launchDesktop(disposable: true)
        openProgram("desktop.retrozilla", group: "web")
        waitForRetroZillaHome()
        capture("retrozilla")
    }

    func testResolution() {
        app.launch()
        let mode = element("library.resolution")
        XCTAssertTrue(mode.waitForExistence(timeout: 15))
        mode.tap()
        let scaled = element("mode.scaled")
        XCTAssertTrue(scaled.waitForExistence(timeout: 8), app.debugDescription)
        capture("Resolutions")
        scaled.tap()
        element("library.start").tap()
        waitForWindow("Progman")
        let size = display.frame.size
        XCTAssertEqual(size.width / size.height, 1888.0 / 1312, accuracy: 0.01)
        element("desktop.full").tap()
        XCTAssertTrue(element("desktop.restore").waitForExistence(timeout: 5))
        capture("Fullscreen")
        element("desktop.restore").tap()
        XCTAssertTrue(element("desktop.library").waitForExistence(timeout: 5))
    }

    private func office(_ id: String, _ window: String, launchOnly: Bool = false) {
        launchDesktop()
        openProgram("desktop." + id, group: "office")
        // The main HWND exists before the Office toolkit creates its first
        // document. A bare "Microsoft Word" caption is still splash time.
        var opened: Date?
        let wizard = "Microsoft Office XP Professional with FrontPage 激活向导"
        let document: (XCUIElement) -> Bool = { item in
            guard let value = item.value as? String, !value.hasSuffix("|" + wizard) else { return false }
            if launchOnly { return value.localizedCaseInsensitiveContains(window) }
            guard value.hasPrefix(window + "|") else { return false }
            return value.components(separatedBy: "|").last?.contains("1") == true
        }
        wait(display, for: "new document in \(window)", timeout: 100) { item in
            if (item.value as? String)?.hasSuffix("|" + wizard) == true { return true }
            guard document(item) else { opened = nil; return false }
            if opened == nil { opened = Date() }
            return Date().timeIntervalSince(opened!) > 6
        }
        if let value = display.value as? String, value.hasSuffix("|" + wizard) {
            // Only dismiss the optional wizard. Don't choose an activation
            // method or submit any information.
            keyboard()
            guard (display.value as? String)?.hasSuffix("|" + wizard) == true else {
                XCTFail("Unexpected Office prompt")
                return
            }
            element("Alt").tap()
            element("F4").tap()
            element("desktop.keyboard").tap()
            wait(display, for: "unobscured Office window", timeout: 5) { $0.frame.width > 650 }
            // Office XP presents a second page with an Exit button inside
            // the same window. Both "later" and "exit" are at the right.
            if let current = display.value as? String, current == value {
                let fields = current.components(separatedBy: "|")
                guard fields.count == 4, let x = Int(fields[1]), let y = Int(fields[2]),
                      (0...195).contains(x), (0...140).contains(y) else {
                    XCTFail("Unexpected wizard dimensions")
                    return
                }
                point(CGFloat(x + 535), CGFloat(y + 437)).tap()
            }
        }
        wait(display, for: "active \(window) document", timeout: 60, condition: document)
        capture(id + "-ready")
    }

    func testWord() {
        office("word", "OpusApp")
        keyboard()
        app.typeText("Neo98 简体中文\nWord XP on iPad")
        element("desktop.keyboard").tap()
        // Word can display the first few characters before it loads the
        // Chinese font and consumes the rest of the posted input.
        waitForWindow("OpusApp", settle: 5)
        capture("word")
    }

    func testExcel() {
        office("excel", "XLMAIN")
        keyboard()
        app.typeText("37\n5\n=sum(a1:a2)\n")
        element("desktop.keyboard").tap()
        waitForWindow("XLMAIN", settle: 2)
        capture("excel")
    }

    func testPowerPoint() {
        office("powerpoint", "PP10FrameClass")
        point(292, 242).tap()
        keyboard()
        app.typeText("Neo98 iPad")
        element("desktop.keyboard").tap()
        waitForWindow("PP10FrameClass", settle: 2)
        capture("powerpoint")
    }

    func testAccess() {
        office("access", "Access", launchOnly: true)
    }

    func testFrontPage() {
        office("frontpage", "FrontPage", launchOnly: true)
    }

    // This test drive has no mail account. Stop at the first-run window.
    func testOutlook() {
        checkProgram("outlook", group: "office", names: ["Outlook", "配置文件"], timeout: 60)
    }

    #if targetEnvironment(simulator)
    func testStartMenuKeys() {
        launchDesktop()
        XCUIDevice.shared.orientation = .portrait
        let win = element("desktop.key.91")
        let esc = element("desktop.key.27")
        wait(win, for: "portrait Win key") { $0.isHittable }
        waitForWindow("Progman", settle: 4)
        // Explorer may keep focus on the taskbar after Esc. Check the
        // actual Windows 98 banner at the left edge of the open Start menu.
        func banner(_ item: XCUIElement) -> Data {
            let screen = item.screenshot().image
            return UIGraphicsImageRenderer(size: CGSize(width: 16, height: 120)).pngData { _ in
                screen.draw(in: CGRect(x: -6, y: -420, width: 800, height: 600))
            }
        }
        let desktop = banner(display)
        func checkStart(_ name: String) {
            wait(display, for: "Start menu from " + name, timeout: 7) { item in
                (item.value as? String)?.hasPrefix("Shell_TrayWnd|") == true && banner(item) != desktop
            }
            capture(name)
            esc.tap()
            wait(display, for: "Start menu dismissed", timeout: 5) { item in
                banner(item) == desktop
            }
            // Each shortcut starts from the same foreground window.
            point(450, 300).tap()
            waitForWindow("Progman")
        }
        win.tap()
        checkStart("VirtualWin")
        element("desktop.shortcuts").tap()
        element("desktop.shortcut.2.27").tap()
        checkStart("VirtualControlEscape")
        element("desktop.shortcuts").tap()
        // XCUI may omit modifiers on the first synthesized key. Verify
        // that W alone still reaches the desktop without opening Start.
        app.typeKey("w", modifierFlags: [])
        waitForWindow("Progman", settle: 0.5)
        app.typeKey("w", modifierFlags: [.control, .alternate])
        checkStart("HardwareStart")
        element("desktop.capture").tap()
        app.typeKey("w", modifierFlags: [.control, .alternate])
        checkStart("CapturedStart")
        element("desktop.capture").tap()
    }

    func testVolumeKeys() throws {
        launchDesktop()
        XCUIDevice.shared.orientation = .portrait
        let mute = element("desktop.key.173"), down = element("desktop.key.174"), up = element("desktop.key.175")
        wait(mute, for: "master volume") { $0.isHittable && ($0.value as? String)?.hasSuffix("%") == true }
        waitForWindow("Progman", settle: 3)
        for (key, vk) in [(mute, 45), (down, 36), (up, 33)] {
            let navigation = element("desktop.key.\(vk)")
            XCTAssertEqual(key.frame.midX, navigation.frame.midX, accuracy: 1)
            XCTAssertEqual(key.frame.maxY, navigation.frame.minY, accuracy: 1)
        }
        let initial = try XCTUnwrap(mute.value as? String)
        let start = try XCTUnwrap(Int(initial.filter { $0.isNumber }))
        let muted = initial.hasPrefix("已静音")
        let step = start >= 5 ? -5 : 5
        func verify(_ level: Int, _ quiet: Bool) {
            let expected = (quiet ? "已静音 " : "音量 ") + String(level) + "%"
            wait(mute, for: expected, timeout: 5) { ($0.value as? String) == expected }
        }
        (step < 0 ? down : up).tap()
        verify(start + step, muted)
        mute.tap()
        verify(start + step, !muted)
        capture("Audio")
        (step < 0 ? up : down).tap()
        verify(start, !muted)
        mute.tap()
        verify(start, muted)
        // Persist the restored value before Xcode terminates the test host.
        element("desktop.pause").tap()
        XCTAssertTrue(element("继续运行").waitForExistence(timeout: 5))
        element("desktop.pause").tap()
        wait(mute, for: "resumed mixer") { $0.isHittable }
        verify(start, muted)
        waitForWindow("Progman")
    }

    func testSimulatedMouseButtons() {
        launchDesktop(disposable: true)
        XCUIDevice.shared.orientation = .portrait
        let right = element("desktop.mouse2")
        wait(right, for: "explicit right button") { $0.isHittable }
        waitForWindow("Progman", settle: 4)
        // Device Hub's default Mac click arrives as a finger contact.
        point(500, 290).press(forDuration: 0.9)
        waitForWindow("Progman", settle: 0.6)
        right.tap()
        waitForWindow("#32768", settle: 0.3)
        element("desktop.key.27").tap()
        waitForWindow("Progman")
    }
    #endif

    func testContextMenu() {
        launchDesktop(disposable: true, touchscreen: true)
        // Progman exists before Explorer finishes its first logon.
        wait(element("desktop.programs"), for: "running shell") { $0.isEnabled }
        waitForWindow("Progman", settle: 4)
        point(500, 290).press(forDuration: 0.8)
        waitForWindow("#32768", settle: 0.5)
        capture("Context")
        point(350, 240).tap()
        waitForWindow("Progman")
        openProgram("desktop.notepad")
        waitForWindow("Notepad", text: "")
        point(400, 300).press(forDuration: 0.8)
        waitForWindow("#32768", settle: 0.5)
        capture("EditMenu")
        point(250, 200).tap()
        waitForWindow("Notepad", text: "")
    }

    func testDesktopGestures() throws {
        try desktopGestures(screenshotSuffix: "Plane")
    }

    func testDesktopGesturesTexture() throws {
        app.launchEnvironment["NEO98_FLUTTER_TEXTURE"] = "1"
        try desktopGestures(screenshotSuffix: "Texture")
    }

    private func desktopGestures(screenshotSuffix: String) throws {
        launchDesktop(disposable: true)
        openProgram("desktop.calc")
        waitForWindow("SciCalc", text: "0.")
        let fields = try XCTUnwrap(display.value as? String).components(separatedBy: "|")
        let x = CGFloat(try XCTUnwrap(Int(fields[1])))
        let y = CGFloat(try XCTUnwrap(Int(fields[2])))
        point(x + 65, y + 11).press(forDuration: 0.12, thenDragTo: point(x + 160, y + 75))
        wait(display, for: "moved calculator") { item in
            guard let value = item.value as? String, value.hasPrefix("SciCalc|") else { return false }
            let frame = value.components(separatedBy: "|")
            guard frame.count == 4, let left = Int(frame[1]), let top = Int(frame[2]) else { return false }
            return CGFloat(left) > x + 40 && CGFloat(top) > y + 25
        }
        let resolution = "800 × 600"
        XCTAssertTrue(display.label.contains(resolution))
        XCTAssertFalse(display.label.contains("，缩放 "))
        capture("Drag" + screenshotSuffix)
        display.pinch(withScale: 1.8, velocity: 1.5)
        wait(display, for: "zoomed desktop") { item in
            let prefix = "Windows 98 桌面，" + resolution + "，缩放 "
            let label = item.label
            guard label.hasPrefix(prefix), label.hasSuffix("%"),
                  let zoom = Int(label.dropFirst(prefix.count).dropLast()) else { return false }
            return zoom > 108
        }
        capture("Zoom" + screenshotSuffix)
    }

    func testNotepadSave() {
        launchDesktop()
        openProgram("desktop.notepad")
        waitForWindow("Notepad")
        keyboard()
        app.typeText("Neo98 中文存盘")
        waitForWindow("Notepad", text: "Neo98 中文存盘")
        // Win98 Notepad's File > Save As menu accelerators.
        latch("Alt")
        app.typeText("f")
        app.typeText("a")
        waitForWindow("#32770")
        // A new filename for each run. Keep previous test files untouched.
        let file = "N98" + String(UUID().uuidString.prefix(5)) + ".TXT"
        app.typeText("c:\\" + file.lowercased() + "\n")
        waitForWindow("Notepad", text: "Neo98 中文存盘")
        element("desktop.keyboard").tap()
        print("Saved \(file)")
        capture("Saved")
        // Force a new iOS process and read it back via the Win98 Open dialog.
        element("desktop.pause").tap()
        XCTAssertTrue(element("继续运行").waitForExistence(timeout: 5))
        app.terminate()
        launchDesktop()
        openProgram("desktop.notepad")
        waitForWindow("Notepad", text: "")
        keyboard()
        // The Chinese Win98 SE Notepad menu uses Alt+F, O. Its accelerator
        // table has Ctrl+X/C/V/Z but no Ctrl+O.
        latch("Alt")
        app.typeText("f")
        app.typeText("o")
        waitForWindow("#32770")
        app.typeText("c:\\" + file.lowercased() + "\n")
        waitForWindow("Notepad", text: "Neo98 中文存盘")
        element("desktop.keyboard").tap()
        capture("Reopened")
    }

    func testPunctuation() {
        launchDesktop()
        openProgram("desktop.notepad")
        waitForWindow("Notepad")
        keyboard()
        element("半角").tap()
        let text = "dir /a c:\\command.com>c:\\temp.txt"
        app.typeText(text)
        waitForWindow("Notepad", text: text)
    }

    func testDesktop() throws {
        app.launchArguments.append("--test-classic")
        app.launch()
        let start = element("library.start")
        XCTAssertTrue(start.waitForExistence(timeout: 15), app.debugDescription)
        XCTAssertLessThan(start.frame.height, 120)
        capture("Library")
        start.tap()
        waitForWindow("Progman")
        capture("Desktop")

        openProgram("desktop.calc")
        waitForWindow("SciCalc", text: "0.")
        let fields = try XCTUnwrap(display.value as? String).components(separatedBy: "|")
        let x = CGFloat(try XCTUnwrap(Int(fields[1])))
        let y = CGFloat(try XCTUnwrap(Int(fields[2])))
        // Win98 SE standard calculator, coordinates relative to the current
        // top-level window. Compute 37 + 5 using five actual touchscreen taps.
        for (dx, dy) in [(153, 183), (75, 123), (192, 213), (114, 153), (231, 213)] {
            point(x + CGFloat(dx), y + CGFloat(dy)).tap()
        }
        waitForWindow("SciCalc", text: "42.")
        capture("Calculator")
        element("desktop.pause").tap()
        XCTAssertTrue(element("继续运行").waitForExistence(timeout: 5))
        element("继续运行").tap()
        element("desktop.library").tap()
        XCTAssertTrue(start.waitForExistence(timeout: 5))
        start.tap()
        waitForWindow("SciCalc", text: "42.")

        openProgram("desktop.notepad")
        waitForWindow("Notepad")
        element("desktop.keyboard").tap()
        XCTAssertTrue(element("Esc").waitForExistence(timeout: 5))
        app.typeText("简体中文98")
        waitForWindow("Notepad", text: "简体中文98")
        element("desktop.keyboard").tap()
        XCUIDevice.shared.orientation = .portrait
        waitForWindow("Notepad", text: "简体中文98")
        capture("Notepad")
    }
}
