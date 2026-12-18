import Foundation
import AppKit
import CoreGraphics
import CoreMedia
import CoreVideo
import ScreenCaptureKit
import ApplicationServices
import CVirtualDisplay

// MARK: - JSON Line Event Emitter

final class JsonEmitter {
    private let lock = NSLock()

    func emit(_ dict: [String: Any]) {
        guard JSONSerialization.isValidJSONObject(dict),
              let data = try? JSONSerialization.data(withJSONObject: dict, options: []),
              let text = String(data: data, encoding: .utf8) else {
            return
        }
        lock.lock()
        fputs(text + "\n", stdout)
        fflush(stdout)
        lock.unlock()
    }

    func log(_ message: String) {
        emit(["event": "log", "message": message])
    }
}

let emitter = JsonEmitter()

// MARK: - Runtime Config

func normalizeRotation(_ deg: Int) -> Int {
    let n = ((deg % 360) + 360) % 360
    switch n {
    case 90, 180, 270: return n
    default: return 0
    }
}

struct BridgeConfig {
    var serial: String = ""
    var transport: String = "wifi"   // Default forced wireless Wi-Fi ("wifi" | "auto" | "usb")
    var host: String = ""            // Optional direct Wi-Fi IP
    var fps: Int = 60
    var quality: Int = 80
    var brightness: Int = 75
    var rotation: Int = 0
    var touchEnabled: Bool = true
    var hiDPI: Bool = false
    var hybridDirty: Bool = true
    var virtualOnly: Bool = false
    var standbyTimeout: Int = 6
    var placement: String = "auto"
}

func placementCode(_ name: String) -> Int32 {
    switch name.lowercased() {
    case "right": return MD_PLACEMENT_RIGHT
    case "below": return MD_PLACEMENT_BELOW
    case "left":  return MD_PLACEMENT_LEFT
    default:      return MD_PLACEMENT_AUTO
    }
}

// MARK: - Touch Injection (CGEvent mapped onto virtual display bounds)

final class TouchInjector {
    private var lastPoint: CGPoint = .zero
    private var isDown: Bool = false

    // Serialized with touch delivery under the controller's state lock.
    func release() {
        guard isDown else { return }
        isDown = false
        CGEvent(mouseEventSource: nil, mouseType: .leftMouseUp, mouseCursorPosition: lastPoint,
                mouseButton: .left)?.post(tap: .cghidEventTap)
    }

    func handleTouch(displayID: CGDirectDisplayID, action: UInt8, x: UInt16, y: UInt16, rotationDeg: Int) {
        guard displayID != 0 else { return }
        let bounds = CGDisplayBounds(displayID)
        guard bounds.width > 0, bounds.height > 0 else { return }

        // Firmware always reports raw 0-deg landscape touch coordinates (tx: 0..1279, ty: 0..451).
        let tx = Double(min(Int(x), Int(MD_LOGICAL_W) - 1))
        let ty = Double(min(Int(y), Int(MD_LOGICAL_H) - 1))
        let maxX = Double(MD_LOGICAL_W - 1)
        let maxY = Double(MD_LOGICAL_H - 1)

        let nx: Double
        let ny: Double
        switch normalizeRotation(rotationDeg) {
        case 90:
            nx = (maxY - ty) / maxY
            ny = tx / maxX
        case 180:
            nx = (maxX - tx) / maxX
            ny = (maxY - ty) / maxY
        case 270:
            nx = ty / maxY
            ny = (maxX - tx) / maxX
        default:
            nx = tx / maxX
            ny = ty / maxY
        }

        let pt = CGPoint(
            x: bounds.origin.x + nx * max(0, bounds.width - 1),
            y: bounds.origin.y + ny * max(0, bounds.height - 1)
        )
        lastPoint = pt

        let eventType: CGEventType
        switch UInt32(action) {
        case MD_TOUCH_DOWN:
            isDown = true
            eventType = .leftMouseDown
        case MD_TOUCH_MOVE:
            eventType = isDown ? .leftMouseDragged : .mouseMoved
        case MD_TOUCH_UP:
            guard isDown else { return }
            isDown = false
            eventType = .leftMouseUp
        default:
            return
        }

        if let ev = CGEvent(mouseEventSource: nil,
                            mouseType: eventType,
                            mouseCursorPosition: pt,
                            mouseButton: .left) {
            ev.post(tap: .cghidEventTap)
        }
    }
}

// MARK: - Stream Output Handler

final class FrameCaptureDelegate: NSObject, SCStreamOutput, SCStreamDelegate {
    private let onFrame: (CVPixelBuffer) -> Void
    private let onError: (Error) -> Void

    init(onFrame: @escaping (CVPixelBuffer) -> Void, onError: @escaping (Error) -> Void) {
        self.onFrame = onFrame
        self.onError = onError
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen,
              sampleBuffer.isValid,
              let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else {
            return
        }
        onFrame(pixelBuffer)
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        onError(error)
    }
}

// MARK: - Main Controller

final class MacDisplayController {
    private let stateLock = NSLock()
    private var config: BridgeConfig
    private var running = true

    private var usbLink: OpaquePointer?
    private var connectedSerial: String = ""
    private var connectedTransport: String = "none"
    private var connectedHost: String = ""
    private var wifiSupported = false
    private var virtualDisplay: OpaquePointer?
    private var displayID: CGDirectDisplayID = 0
    private var scStream: SCStream?
    private var scDelegate: FrameCaptureDelegate?

    private let encoder: OpaquePointer
    private let sendQueue = DispatchQueue(label: "com.sila.macdisplay.send", qos: .userInteractive)
    private let captureQueue = DispatchQueue(label: "com.sila.macdisplay.capture", qos: .userInteractive)
    private let lifecycleQueue = DispatchQueue(label: "com.sila.macdisplay.lifecycle", qos: .userInitiated)
    private let usbReadGroup = DispatchGroup()
    private let touchInjector = TouchInjector()

    // One retained sample, replaced on arrival. The serial sender owns the encoder.
    private var latestFrame: CVPixelBuffer?
    private var framePending = false
    private var sendScheduled = false
    private var wifiInFlight = 0
    private var wifiInFlightSince = DispatchTime(uptimeNanoseconds: 0)
    private let wifiMaxInFlight = 2
    private var displayCreateFailCount = 0
    private var nextDisplayCreateRetryAt: Date = .distantPast
    private var captureGeneration = 0
    private var restartDisplay = false
    private var restartCapture = false
    private var batchSupported = false
    private var lastReply = DispatchTime.now()
    private var lastResync: DispatchTime?
    private var resyncScheduled = false
    private var lastEncodeMs = 0.0
    private var lastSendMs = 0.0
    private var forceFullFrame = true
    private var configDirty = false
    private var disconnecting = false
    private var captureInProgress = false
    private var nextCaptureRetryAt: Date = .distantPast
    private var activeRotationDeg: Int = 0
    private var wakeObservers: [NSObjectProtocol] = []

    // Telemetry counters
    private var sentFrames = 0
    private var sentBytes: UInt64 = 0
    private var lastEncodeMode = "jpeg"
    private var deviceFpsX10: UInt16 = 0
    private var deviceDecodeMs: UInt16 = 0
    private var usbReadGeneration = 0

    init(config: BridgeConfig) {
        self.config = config
        guard let enc = md_encoder_create() else {
            fatalError("Failed to initialize libturbojpeg encoder")
        }
        self.encoder = enc
        registerWakeObservers()
    }

    deinit {
        md_encoder_destroy(encoder)
    }

    private func registerWakeObservers() {
        let nc = NSWorkspace.shared.notificationCenter
        let onWake: (Notification) -> Void = { [weak self] note in
            self?.handleSystemWake(name: note.name.rawValue)
        }
        wakeObservers = [
            nc.addObserver(forName: NSWorkspace.didWakeNotification, object: nil, queue: nil, using: onWake),
            nc.addObserver(forName: NSWorkspace.screensDidWakeNotification, object: nil, queue: nil, using: onWake),
        ]
    }

    private func removeWakeObservers() {
        let nc = NSWorkspace.shared.notificationCenter
        for obs in wakeObservers {
            nc.removeObserver(obs)
        }
        wakeObservers.removeAll()
    }

    private func handleSystemWake(name: String) {
        emitter.log("Wake notification received (\(name)), verifying USB link and capture")
        stateLock.lock()
        forceFullFrame = true
        touchInjector.release()
        restartCapture = true
        lastReply = .now()
        nextCaptureRetryAt = .distantPast
        let gen = usbReadGeneration
        let hasLink = (usbLink != nil)
        stateLock.unlock()

        if hasLink {
            sendQueue.async { [weak self] in
                guard let self = self else { return }
                let activeLink: OpaquePointer? = self.stateLock.withLock {
                    (self.usbReadGeneration == gen) ? self.usbLink : nil
                }
                guard let link = activeLink else { return }
                if !md_usb_send_ping(link) {
                    self.triggerUsbDisconnect(expectedGen: gen, reason: "USB ping failed after wake")
                }
            }
        }
    }

    func updateConfig(_ updater: (inout BridgeConfig) -> Void) {
        stateLock.lock()
        let oldBrightness = config.brightness
        let oldQuality = config.quality
        let oldRotation = config.rotation
        let oldHiDPI = config.hiDPI
        let oldFps = config.fps
        let oldPlacement = config.placement
        let oldTransport = config.transport
        let oldHost = config.host
        updater(&config)
        config.rotation = normalizeRotation(config.rotation)
        let newCfg = config
        let curDid = displayID
        let curGen = usbReadGeneration
        let hasLink = (usbLink != nil)
        if !config.touchEnabled { touchInjector.release() }
        let rebuild = oldHiDPI != config.hiDPI || oldFps != config.fps
        let reconnect = (oldTransport != config.transport || oldHost != config.host)
        if rebuild { restartDisplay = true }
        if oldBrightness != config.brightness { configDirty = true }
        if oldQuality != config.quality && !rebuild { requestFullFrameLocked() }
        stateLock.unlock()

        if reconnect && hasLink {
            triggerUsbDisconnect(expectedGen: curGen, reason: "Transport config changed (\(newCfg.transport))")
            return
        }

        if !rebuild {
            if oldRotation != newCfg.rotation && curDid != 0 {
                DispatchQueue.main.async { [weak self] in
                    guard let self = self,
                          self.stateLock.withLock({ self.displayID == curDid && self.running }) else { return }
                    let ok = md_virtual_display_set_rotation(curDid, Int32(newCfg.rotation))
                    emitter.log("Requested display rotation=\(newCfg.rotation) deg ok=\(ok)")
                    self.syncSystemDisplayRotationIfNeeded()
                }
            }
            if oldPlacement != newCfg.placement && curDid != 0 {
                DispatchQueue.main.async { [weak self] in
                    guard let self = self,
                          self.stateLock.withLock({ self.displayID == curDid && self.running }) else { return }
                    let ok = md_virtual_display_configure_extended(curDid, placementCode(newCfg.placement))
                    emitter.log("Extended display placement=\(newCfg.placement) ok=\(ok)")
                }
            }
            if oldBrightness != newCfg.brightness {
                pushDeviceConfigIfConnected()
            }
        }
    }

    func syncSystemDisplayRotationIfNeeded() {
        stateLock.lock()
        let did = displayID
        let prevRot = activeRotationDeg
        stateLock.unlock()
        guard did != 0 else { return }
        let sysRot = normalizeRotation(Int(CGDisplayRotation(did).rounded()))
        guard sysRot != prevRot else { return }
        stateLock.withLock {
            guard displayID == did, activeRotationDeg != sysRot else { return }
            touchInjector.release()
            config.rotation = sysRot
            restartCapture = true
        }
    }

    func requestStop() {
        stateLock.withLock {
            running = false
            touchInjector.release()
        }
    }

    private func isRunning() -> Bool {
        stateLock.lock()
        defer { stateLock.unlock() }
        return running
    }

    private func currentConfig() -> BridgeConfig {
        stateLock.lock()
        defer { stateLock.unlock() }
        return config
    }

    func sendWifiProvisioning(ssid: String, password: String) {
        let (hasLink, gen) = stateLock.withLock { (usbLink != nil, usbReadGeneration) }
        guard hasLink else {
            emitter.emit(["event": "wifi_saved", "ok": false, "message": "未连接开发板，请先连接 USB 或 Wi-Fi"])
            return
        }
        sendQueue.async { [weak self] in
            guard let self = self else { return }
            let activeLink: OpaquePointer? = self.stateLock.withLock {
                (self.usbReadGeneration == gen) ? self.usbLink : nil
            }
            guard let link = activeLink else {
                emitter.emit(["event": "wifi_saved", "ok": false, "message": "连接已断开"])
                return
            }
            let ok = ssid.withCString { sPtr in
                password.withCString { pPtr in
                    md_usb_send_wifi(link, sPtr, pPtr)
                }
            }
            if ok {
                emitter.log("Sent Wi-Fi credentials to board (SSID=\(ssid.isEmpty ? "<cleared>" : ssid))")
            } else {
                emitter.emit(["event": "wifi_saved", "ok": false, "message": "下发 Wi-Fi 配置失败"])
            }
        }
    }

    private func openNextLink(cfg: BridgeConfig) -> (link: OpaquePointer, serial: String, transport: String, host: String)? {
        let preferred = cfg.serial.isEmpty ? nil : cfg.serial

        // 1. Try USB 2.0 HS first unless explicitly locked to Wi-Fi
        if cfg.transport != "wifi" {
            var serialBuf = [CChar](repeating: 0, count: 64)
            if let link = md_usb_open(preferred, &serialBuf, serialBuf.count) {
                return (link, String(cString: serialBuf), "usb", "")
            }
        }

        // 2. Try Wi-Fi LAN TCP unless explicitly locked to USB
        if cfg.transport != "usb" {
            if !cfg.host.isEmpty {
                let opened = cfg.host.withCString { md_tcp_open($0, UInt16(MD_WIFI_TCP_PORT), 1200) }
                if let link = opened {
                    return (link, cfg.serial, "wifi", cfg.host)
                }
            } else {
                var wifiList = [md_wifi_device_info_t](repeating: md_wifi_device_info_t(), count: 16)
                let cnt = Int(md_wifi_discover(&wifiList, 16, 400))
                for idx in 0..<cnt {
                    var dev = wifiList[idx]
                    let serial = withUnsafePointer(to: &dev.serial) {
                        $0.withMemoryRebound(to: CChar.self, capacity: 64) { String(cString: $0) }
                    }
                    let ip = withUnsafePointer(to: &dev.ip) {
                        $0.withMemoryRebound(to: CChar.self, capacity: 46) { String(cString: $0) }
                    }
                    if let pref = preferred, !serial.isEmpty, pref.caseInsensitiveCompare(serial) != .orderedSame {
                        continue
                    }
                    let opened = ip.withCString { md_tcp_open($0, dev.port, 1200) }
                    if let link = opened {
                        return (link, serial, "wifi", ip)
                    }
                }
            }
        }

        return nil
    }

    func run() {
        // Stdin JSON command reader
        DispatchQueue.global(qos: .utility).async { [weak self] in
            self?.stdinCommandLoop()
        }

        // Telemetry reporter (every 1s)
        DispatchQueue.global(qos: .utility).async { [weak self] in
            self?.telemetryLoop()
        }

        // Main connection supervisor loop
        while isRunning() {
            let cfg = currentConfig()

            let (isDisconnecting, hasLink) = stateLock.withLock { (disconnecting, usbLink != nil) }
            if isDisconnecting {
                Thread.sleep(forTimeInterval: 0.1)
                continue
            }

            if cfg.virtualOnly {
                ensureDisplayAndCaptureHealthy()
                Thread.sleep(forTimeInterval: 0.5)
                continue
            }

            if !hasLink {
                if let candidate = openNextLink(cfg: cfg) {
                    let link = candidate.link
                    let serial = candidate.serial
                    let xport = candidate.transport
                    let host = candidate.host
                    // Verify fresh link before bringing up the virtual display.
                    // Always keep firmware in raw 0-deg coordinate space; host handles 0/90/180/270 rotation & touch mapping.
                    let cfgOk = md_usb_send_config(link,
                                                   UInt8(clamping: cfg.brightness),
                                                   0,
                                                   UInt8(clamping: cfg.standbyTimeout))
                    var hello = md_smdp_evt_t()
                    var ready = false
                    if cfgOk {
                        let readTimeout: UInt32 = (xport == "wifi") ? 250 : 100
                        for _ in 0..<8 {
                            let rc = md_usb_read_event(link, &hello, readTimeout)
                            if rc < 0 { break }
                            if rc == 1 && hello.type == MD_EVT_HELLO &&
                                hello.v1 == MD_LOGICAL_W && hello.v2 == MD_LOGICAL_H &&
                                hello.flags & 1 == 0 {
                                ready = true
                                break
                            }
                        }
                    }
                    guard ready && isRunning() else {
                        emitter.log("\(xport.uppercased()) configuration not confirmed by HELLO, retrying")
                        md_usb_close(link)
                        Thread.sleep(forTimeInterval: 0.6)
                        continue
                    }

                    stateLock.lock()
                    usbLink = link
                    connectedSerial = serial
                    connectedTransport = xport
                    connectedHost = host
                    usbReadGeneration += 1
                    let gen = usbReadGeneration
                    batchSupported = (UInt32(hello.x) & MD_CAP_BATCH_RGB565) != 0
                    wifiSupported = (UInt32(hello.x) & MD_CAP_WIFI) != 0
                    lastReply = .now()
                    lastResync = nil
                    resyncScheduled = false
                    wifiInFlight = 0
                    wifiInFlightSince = DispatchTime(uptimeNanoseconds: 0)
                    displayCreateFailCount = 0
                    nextDisplayCreateRetryAt = .distantPast
                    deviceFpsX10 = 0
                    deviceDecodeMs = 0
                    forceFullFrame = true
                    nextCaptureRetryAt = .distantPast
                    stateLock.unlock()

                    if xport == "wifi" {
                        emitter.log("Wi-Fi Mac Display connected (ip=\(host) serial=\(serial))")
                    } else {
                        emitter.log("USB Mac Display connected (serial=\(serial))")
                    }
                    startUsbEventReader(link: link, generation: gen)
                    ensureDisplayAndCaptureHealthy()
                } else {
                    let hasDisplay = stateLock.withLock { virtualDisplay != nil }
                    if hasDisplay {
                        emitter.log("Display link disconnected, removing virtual display")
                        teardownVirtualDisplaySync()
                    }
                    Thread.sleep(forTimeInterval: 0.6)
                }
            } else {
                if stateLock.withLock({ configDirty }) {
                    pushDeviceConfigIfConnected()
                }
                ensureDisplayAndCaptureHealthy()
                Thread.sleep(forTimeInterval: 0.25)
            }
        }

        stopAll()
    }

    private func ensureDisplayAndCaptureHealthy() {
        stateLock.lock()
        let hasDisplay = (virtualDisplay != nil)
        let did = displayID
        let hasStream = (scStream != nil)
        let capturing = captureInProgress
        let retryAt = nextCaptureRetryAt
        let dispRetryAt = nextDisplayCreateRetryAt
        let rebuild = restartDisplay
        let recapture = restartCapture
        restartDisplay = false
        restartCapture = false
        let valid = running && !disconnecting && (usbLink != nil || config.virtualOnly)
        stateLock.unlock()
        guard valid else { return }
        if !hasDisplay || rebuild || (did != 0 && CGDisplayIsOnline(did) == 0) {
            if !rebuild && Date() < dispRetryAt { return }
            if hasDisplay { teardownVirtualDisplaySync() }
            startVirtualDisplaySync()
        } else if recapture || (!hasStream && !capturing && Date() >= retryAt) {
            startScreenCapture(displayID: did, configureLayout: false)
        }
    }

    private func pushDeviceConfigIfConnected() {
        stateLock.lock()
        let gen = usbReadGeneration
        let hasLink = (usbLink != nil)
        let cfg = config
        configDirty = false
        stateLock.unlock()

        guard hasLink else { return }
        sendQueue.async { [weak self] in
            guard let self = self else { return }
            let activeLink: OpaquePointer? = self.stateLock.withLock {
                (self.usbReadGeneration == gen) ? self.usbLink : nil
            }
            guard let link = activeLink else { return }
            let ok = md_usb_send_config(link,
                                        UInt8(clamping: cfg.brightness),
                                        0,
                                        UInt8(clamping: cfg.standbyTimeout))
            if !ok {
                self.triggerUsbDisconnect(expectedGen: gen, reason: "USB config send failed")
            }
        }
    }

    private func triggerUsbDisconnect(expectedGen: Int, reason: String = "USB link lost") {
        stateLock.lock()
        guard usbReadGeneration == expectedGen, let link = usbLink else {
            stateLock.unlock()
            return
        }
        usbLink = nil
        connectedSerial = ""
        connectedTransport = "none"
        connectedHost = ""
        usbReadGeneration += 1
        touchInjector.release()
        latestFrame = nil
        framePending = false
        disconnecting = true
        stateLock.unlock()

        emitter.log("\(reason), cleaning up")
        lifecycleQueue.async { [weak self] in
            guard let self = self else {
                md_usb_close(link)
                return
            }
            self.teardownVirtualDisplaySync()
            // Drain any in-flight sendQueue block and reader thread before closing the USB handle.
            self.sendQueue.sync {}
            self.usbReadGroup.wait()
            md_usb_close(link)
            self.stateLock.withLock {
                self.disconnecting = false
            }
        }
    }

    private func startUsbEventReader(link: OpaquePointer, generation: Int) {
        usbReadGroup.enter()
        DispatchQueue.global(qos: .userInteractive).async { [weak self] in
            var failed = false
            defer {
                self?.usbReadGroup.leave()
                if failed {
                    self?.triggerUsbDisconnect(expectedGen: generation, reason: "USB event read error")
                }
            }

            var evt = md_smdp_evt_t()
            while let self = self, self.isRunning() {
                self.stateLock.lock()
                let valid = (self.usbReadGeneration == generation && self.usbLink == link)
                self.stateLock.unlock()
                if !valid {
                    break
                }

                let rc = md_usb_read_event(link, &evt, 120)
                if rc < 0 {
                    failed = true
                    break
                }
                if rc == 0 {
                    continue
                }

                self.stateLock.lock()
                guard self.usbReadGeneration == generation, self.running else {
                    self.stateLock.unlock()
                    break
                }
                self.lastReply = .now()
                if evt.type == MD_EVT_TOUCH && self.config.touchEnabled && !self.restartCapture &&
                    !self.restartDisplay && self.scStream != nil {
                    self.touchInjector.handleTouch(displayID: self.displayID, action: evt.flags,
                                                   x: evt.x, y: evt.y, rotationDeg: self.activeRotationDeg)
                }
                self.stateLock.unlock()
                switch UInt32(evt.type) {
                case MD_EVT_RESYNC:
                    self.stateLock.withLock {
                        self.wifiInFlight = 0
                        let now = DispatchTime.now()
                        guard self.usbReadGeneration == generation, !self.resyncScheduled else { return }
                        if let last = self.lastResync, now < last + .milliseconds(250) {
                            // Retry even on an entirely static desktop. Bound repeated failures to 4 Hz.
                            self.resyncScheduled = true
                            self.sendQueue.asyncAfter(deadline: last + .milliseconds(250)) { [weak self] in
                                guard let self = self else { return }
                                self.stateLock.withLock {
                                    guard self.usbReadGeneration == generation else { return }
                                    self.resyncScheduled = false
                                    self.lastResync = .now()
                                    self.requestFullFrameLocked()
                                }
                            }
                            return
                        }
                        self.lastResync = now
                        self.requestFullFrameLocked()
                    }
                case MD_EVT_TOUCH:
                    let actionName = evt.flags == UInt8(MD_TOUCH_DOWN) ? "down"
                        : (evt.flags == UInt8(MD_TOUCH_MOVE) ? "move" : "up")
                    emitter.emit([
                        "event": "touch",
                        "action": actionName,
                        "x": Int(evt.x),
                        "y": Int(evt.y),
                    ])
                case MD_EVT_ACK:
                    if evt.flags == 3 {
                        emitter.emit([
                            "event": "wifi_saved",
                            "ok": evt.v1 == 0,
                        ])
                    } else {
                        self.stateLock.lock()
                        self.deviceDecodeMs = evt.v1
                        self.deviceFpsX10 = evt.v2
                        if self.wifiInFlight > 0 {
                            self.wifiInFlight -= 1
                        }
                        if self.framePending {
                            self.scheduleSendLocked()
                        }
                        self.stateLock.unlock()
                    }
                case MD_EVT_HELLO:
                    emitter.emit([
                        "event": "hello",
                        "width": Int(evt.v1),
                        "height": Int(evt.v2),
                        "orientation": Int(evt.flags & 0x01),
                        "brightness": Int((evt.flags >> 1) & 0x7F),
                    ])
                case MD_EVT_KEY:
                    emitter.emit([
                        "event": "key",
                        "pressed": evt.flags != 0,
                    ])
                default:
                    break
                }
            }
        }
    }

    private func startVirtualDisplaySync() {
        let cfg = currentConfig()
        var createdHandle: OpaquePointer?
        DispatchQueue.main.sync {
            createdHandle = md_virtual_display_create(MD_LOGICAL_W,
                                                      MD_LOGICAL_H,
                                                      Double(cfg.fps),
                                                      cfg.hiDPI,
                                                      "Sila Mac Display")
        }
        guard let handle = createdHandle else {
            stateLock.lock()
            displayCreateFailCount += 1
            let fails = displayCreateFailCount
            nextDisplayCreateRetryAt = Date().addingTimeInterval(min(5.0, Double(fails) * 1.0))
            stateLock.unlock()
            if fails == 1 || fails % 20 == 0 {
                emitter.emit(["event": "error", "message": "CGVirtualDisplay creation failed (attempt \(fails))"])
            }
            return
        }
        let did = CGDirectDisplayID(md_virtual_display_id(handle))
        stateLock.lock()
        displayCreateFailCount = 0
        nextDisplayCreateRetryAt = .distantPast
        guard running, !disconnecting, usbLink != nil || config.virtualOnly else {
            stateLock.unlock()
            DispatchQueue.main.sync { md_virtual_display_destroy(handle) }
            return
        }
        virtualDisplay = handle
        displayID = did
        activeRotationDeg = normalizeRotation(Int(CGDisplayRotation(did).rounded()))
        forceFullFrame = true
        stateLock.unlock()

        emitter.log("Created virtual display id=\(did) (\(MD_LOGICAL_W)x\(MD_LOGICAL_H)@\(cfg.fps)Hz hiDPI=\(cfg.hiDPI))")

        startScreenCapture(displayID: did, configureLayout: true)
    }

    private func invalidateCaptureLocked() -> SCStream? {
        let old = scStream
        captureGeneration += 1
        scStream = nil
        scDelegate = nil
        captureInProgress = false
        latestFrame = nil
        framePending = false
        forceFullFrame = true
        touchInjector.release()
        return old
    }

    private func teardownVirtualDisplaySync() {
        stateLock.lock()
        let old = invalidateCaptureLocked()
        let handle = virtualDisplay
        virtualDisplay = nil
        displayID = 0
        stateLock.unlock()

        if let old = old {
            Task { try? await old.stopCapture() }
        }
        if let handle = handle {
            if Thread.isMainThread {
                md_virtual_display_destroy(handle)
            } else {
                DispatchQueue.main.sync {
                    md_virtual_display_destroy(handle)
                }
            }
        }
    }

    private func captureIsCurrent(_ id: CGDirectDisplayID, _ generation: Int) -> Bool {
        stateLock.withLock {
            running && !disconnecting && displayID == id && captureGeneration == generation
        }
    }

    private func startScreenCapture(displayID: CGDirectDisplayID, configureLayout: Bool) {
        stateLock.lock()
        guard running, !disconnecting, displayID != 0, self.displayID == displayID else {
            stateLock.unlock()
            return
        }
        let old = invalidateCaptureLocked()
        let generation = captureGeneration
        captureInProgress = true
        stateLock.unlock()
        lifecycleQueue.asyncAfter(deadline: .now() + 8) { [weak self] in
            guard let self = self else { return }
            self.stateLock.withLock {
                guard self.captureGeneration == generation, self.captureInProgress else { return }
                _ = self.invalidateCaptureLocked()
                self.nextCaptureRetryAt = Date().addingTimeInterval(1)
            }
        }
        Task { [weak self] in
            if let old = old { try? await old.stopCapture() }
            await self?.openCapture(displayID: displayID, generation: generation, configureLayout: configureLayout)
        }
    }

    private func openCapture(displayID: CGDirectDisplayID, generation: Int, configureLayout: Bool) async {
        defer {
            stateLock.withLock {
                if captureGeneration == generation { captureInProgress = false }
            }
        }
        func retry(after seconds: Double) {
            stateLock.withLock {
                if captureGeneration == generation { nextCaptureRetryAt = Date().addingTimeInterval(seconds) }
            }
        }
        // Allow WindowServer a moment to register the brand new virtual display or rotation change
        var targetDisplay: SCDisplay?
        for _ in 0..<25 {
            guard captureIsCurrent(displayID, generation) else { return }
            do {
                let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
                if let match = content.displays.first(where: { $0.displayID == displayID }) {
                    targetDisplay = match
                    break
                }
            } catch {
                emitter.emit([
                    "event": "error",
                    "code": "screen_recording_permission",
                    "message": "ScreenCaptureKit failed (check macOS Screen Recording permission): \(error.localizedDescription)",
                ])
                retry(after: 5)
                return
            }
            try? await Task.sleep(nanoseconds: 150_000_000)
        }

        guard var scDisplay = targetDisplay else {
            emitter.emit(["event": "error", "message": "Virtual display id=\(displayID) not visible in ScreenCaptureKit"])
            retry(after: 2)
            return
        }

        let cfg = currentConfig()
        if configureLayout {
            let pCode = placementCode(cfg.placement)
            await MainActor.run {
                guard self.captureIsCurrent(displayID, generation) else { return }
                let ok = md_virtual_display_configure_extended(displayID, pCode)
                let curSysRot = normalizeRotation(Int(CGDisplayRotation(displayID).rounded()))
                if cfg.rotation != 0 && cfg.rotation != curSysRot {
                    _ = md_virtual_display_set_rotation(displayID, Int32(cfg.rotation))
                }
                let b = CGDisplayBounds(displayID)
                emitter.log("Configured extended display id=\(displayID) placement=\(cfg.placement) ok=\(ok) rot=\(Int(CGDisplayRotation(displayID).rounded())) bounds=(\(Int(b.origin.x)),\(Int(b.origin.y)) \(Int(b.size.width))x\(Int(b.size.height)))")
            }
            // Wait briefly if rotation was just applied so SCShareableContent sees updated dimensions
            try? await Task.sleep(nanoseconds: 250_000_000)
            if let refreshed = try? await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false),
               let match = refreshed.displays.first(where: { $0.displayID == displayID }) {
                scDisplay = match
            }
        }

        guard captureIsCurrent(displayID, generation) else { return }
        let liveRot = normalizeRotation(Int(CGDisplayRotation(displayID).rounded()))
        let capW = (liveRot == 90 || liveRot == 270) ? Int(MD_PANEL_W) : Int(MD_LOGICAL_W)
        let capH = (liveRot == 90 || liveRot == 270) ? Int(MD_PANEL_H) : Int(MD_LOGICAL_H)
        guard stateLock.withLock({ () -> Bool in
            guard running, captureGeneration == generation else { return false }
            activeRotationDeg = liveRot
            config.rotation = liveRot
            forceFullFrame = true
            return true
        }) else { return }

        let filter = SCContentFilter(display: scDisplay, excludingWindows: [])
        let streamCfg = SCStreamConfiguration()
        streamCfg.width = capW
        streamCfg.height = capH
        streamCfg.pixelFormat = kCVPixelFormatType_32BGRA
        streamCfg.showsCursor = true
        streamCfg.queueDepth = 3
        streamCfg.minimumFrameInterval = CMTime(value: 1, timescale: CMTimeScale(max(10, min(60, cfg.fps))))

        let delegate = FrameCaptureDelegate(
            onFrame: { [weak self] pixelBuffer in
                self?.handleCapturedFrame(pixelBuffer, generation: generation)
            },
            onError: { [weak self] err in
                guard let self = self else { return }
                self.stateLock.withLock {
                    guard self.captureGeneration == generation else { return }
                    _ = self.invalidateCaptureLocked()
                    self.nextCaptureRetryAt = Date().addingTimeInterval(1.5)
                    emitter.log("SCStream stopped with error: \(err.localizedDescription)")
                }
            }
        )

        let stream = SCStream(filter: filter, configuration: streamCfg, delegate: delegate)
        do {
            try stream.addStreamOutput(delegate, type: .screen, sampleHandlerQueue: captureQueue)
            try await stream.startCapture()
            let accepted = stateLock.withLock { () -> Bool in
                guard running, !disconnecting, self.displayID == displayID,
                      captureGeneration == generation else { return false }
                scStream = stream
                scDelegate = delegate
                nextCaptureRetryAt = .distantPast
                return true
            }
            guard accepted else {
                try? await stream.stopCapture()
                return
            }
            emitter.log("ScreenCaptureKit streaming started on display id=\(displayID) (\(capW)x\(capH) rot=\(liveRot) deg)")
        } catch {
            emitter.emit(["event": "error", "message": "Failed to start SCStream: \(error.localizedDescription)"])
            retry(after: 2)
        }
    }

    private func requestFullFrameLocked() {
        forceFullFrame = true
        if latestFrame != nil { scheduleSendLocked() }
    }

    private func handleCapturedFrame(_ pixelBuffer: CVPixelBuffer, generation: Int) {
        stateLock.withLock {
            guard running, captureGeneration == generation, !disconnecting,
                  config.virtualOnly || usbLink != nil else { return }
            latestFrame = pixelBuffer
            scheduleSendLocked()
        }
    }

    private func scheduleSendLocked() {
        framePending = true
        guard !sendScheduled else { return }
        if connectedTransport == "wifi" && wifiInFlight >= wifiMaxInFlight {
            if DispatchTime.now() < wifiInFlightSince + .milliseconds(250) {
                return
            }
            wifiInFlight = 0
        }
        sendScheduled = true
        sendQueue.async { [weak self] in self?.sendLatestFrame() }
    }

    private func sendLatestFrame() {
        stateLock.lock()
        sendScheduled = false
        guard running, framePending, let pixelBuffer = latestFrame, !disconnecting,
              config.virtualOnly || usbLink != nil else {
            stateLock.unlock()
            return
        }
        let isWifi = (connectedTransport == "wifi")
        if isWifi && wifiInFlight >= wifiMaxInFlight &&
           DispatchTime.now() < wifiInFlightSince + .milliseconds(250) {
            stateLock.unlock()
            return
        }
        framePending = false
        let cfg = config
        let gen = usbReadGeneration
        let streamGen = captureGeneration
        let rotDeg = activeRotationDeg
        let forceFull = forceFullFrame
        let batch = batchSupported || cfg.virtualOnly
        let link = usbLink
        let effQuality = (isWifi && wifiInFlight > 0) ? min(cfg.quality, 68) : cfg.quality
        forceFullFrame = false
        stateLock.unlock()

        let start = DispatchTime.now().uptimeNanoseconds
        guard CVPixelBufferLockBaseAddress(pixelBuffer, .readOnly) == kCVReturnSuccess else {
            stateLock.withLock { forceFullFrame = true }
            return
        }
        guard let base = CVPixelBufferGetBaseAddress(pixelBuffer) else {
            CVPixelBufferUnlockBaseAddress(pixelBuffer, .readOnly)
            stateLock.withLock { forceFullFrame = true }
            return
        }
        md_encoder_set_batch(encoder, batch)
        var info = md_encoded_frame_t()
        let packet = md_encoder_process_bgra(
            encoder, base.assumingMemoryBound(to: UInt8.self),
            UInt32(CVPixelBufferGetWidth(pixelBuffer)), UInt32(CVPixelBufferGetHeight(pixelBuffer)),
            UInt32(CVPixelBufferGetBytesPerRow(pixelBuffer)), Int32(rotDeg), Int32(effQuality),
            forceFull, cfg.hybridDirty, &info
        )
        CVPixelBufferUnlockBaseAddress(pixelBuffer, .readOnly)
        guard let packet = packet, info.has_update, info.packet_bytes > 0 else { return }
        guard stateLock.withLock({ running && captureGeneration == streamGen && usbReadGeneration == gen }) else {
            md_encoder_reset_history(encoder)
            return
        }
        let encoded = DispatchTime.now().uptimeNanoseconds
        // The encoder's packet stays valid until the next call on this serial queue.
        if let link = link, !md_usb_send_bulk(link, packet, info.packet_bytes, 500) {
            md_encoder_reset_history(encoder)
            triggerUsbDisconnect(expectedGen: gen, reason: "USB bulk send failed")
            return
        }
        let sent = DispatchTime.now().uptimeNanoseconds
        stateLock.withLock {
            guard usbReadGeneration == gen, captureGeneration == streamGen else { return }
            if isWifi {
                wifiInFlight += 1
                wifiInFlightSince = .now()
            }
            sentFrames += 1
            sentBytes += UInt64(info.packet_bytes)
            lastEncodeMode = UInt32(info.cmd) == MD_CMD_FRAME_RGB565 ? "rgb565" : "jpeg"
            lastEncodeMs = Double(encoded - start) / 1_000_000
            lastSendMs = Double(sent - encoded) / 1_000_000
            if framePending {
                scheduleSendLocked()
            }
        }
    }

    private func telemetryLoop() {
        var lastTime = Date()
        var idleTicks = 0
        while isRunning() {
            Thread.sleep(forTimeInterval: 1.0)
            let now = Date()
            let dt = max(0.1, now.timeIntervalSince(lastTime))
            lastTime = now

            stateLock.lock()
            let frames = sentFrames
            let bytes = sentBytes
            sentFrames = 0
            sentBytes = 0
            let hasLink = (usbLink != nil)
            let gen = usbReadGeneration
            let serial = connectedSerial
            let xport = connectedTransport
            let host = connectedHost
            let wifiCap = wifiSupported
            let did = displayID
            let cfg = config
            let devFps = Double(deviceFpsX10) / 10.0
            let devMs = Int(deviceDecodeMs)
            let mode = lastEncodeMode
            let encodeMs = lastEncodeMs
            let sendMs = lastSendMs
            let timedOut = hasLink && DispatchTime.now() > lastReply + .seconds(6)
            let rotDeg = activeRotationDeg
            stateLock.unlock()

            if timedOut {
                triggerUsbDisconnect(expectedGen: gen, reason: "USB event timeout")
                continue
            }
            // Send lightweight PING keepalive on static desktop so device stays out of standby
            // and silently dropped USB handles are detected promptly.
            if hasLink {
                if frames == 0 {
                    idleTicks += 1
                    if idleTicks >= max(1, min(2, cfg.standbyTimeout / 2)) {
                        idleTicks = 0
                        sendQueue.async { [weak self] in
                            guard let self = self else { return }
                            let activeLink: OpaquePointer? = self.stateLock.withLock {
                                (self.usbReadGeneration == gen) ? self.usbLink : nil
                            }
                            guard let link = activeLink else { return }
                            if !md_usb_send_ping(link) {
                                self.triggerUsbDisconnect(expectedGen: gen, reason: "USB keepalive ping failed")
                            }
                        }
                    }
                } else {
                    idleTicks = 0
                }
            } else {
                idleTicks = 0
            }

            let hostFps = Double(frames) / dt
            let kbps = Int((Double(bytes) * 8.0 / 1000.0) / dt)

            // Also poll CGDisplayRotation in case user changed rotation in macOS System Settings
            syncSystemDisplayRotationIfNeeded()

            emitter.emit([
                "event": "status",
                "connected": hasLink,
                "transport": xport,
                "host": host,
                "wifi_capable": wifiCap,
                "virtual_only": cfg.virtualOnly,
                "serial": serial,
                "display_id": Int(did),
                "fps": (hostFps * 10.0).rounded() / 10.0,
                "device_fps": devFps,
                "device_decode_ms": devMs,
                "encode_ms": (encodeMs * 100).rounded() / 100,
                "send_ms": (sendMs * 100).rounded() / 100,
                "kbps": kbps,
                "mode": mode,
                "brightness": cfg.brightness,
                "rotation": rotDeg,
                "orientation": rotDeg == 180 ? 1 : 0,
                "quality": cfg.quality,
                "touch": cfg.touchEnabled,
                "hidpi": cfg.hiDPI,
                "hybrid": cfg.hybridDirty,
            ])
        }
    }

    private func stdinCommandLoop() {
        while let line = readLine(strippingNewline: true) {
            let trimmed = line.trimmingCharacters(in: .whitespacesAndNewlines)
            if trimmed.isEmpty { continue }
            guard let data = trimmed.data(using: .utf8),
                  let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let cmd = json["cmd"] as? String else {
                continue
            }

            switch cmd {
            case "stop":
                requestStop()
                return
            case "set_config":
                updateConfig { cfg in
                    if let b = json["brightness"] as? Int { cfg.brightness = max(0, min(100, b)) }
                    if let r = json["rotation"] as? Int {
                        cfg.rotation = normalizeRotation(r)
                    } else if let o = json["orientation"] as? Int {
                        cfg.rotation = (o != 0) ? 180 : 0
                    }
                    if let q = json["quality"] as? Int { cfg.quality = max(40, min(95, q)) }
                    if let f = json["fps"] as? Int { cfg.fps = max(15, min(60, f)) }
                    if let t = json["touch"] as? Bool { cfg.touchEnabled = t }
                    if let h = json["hidpi"] as? Bool { cfg.hiDPI = h }
                    if let d = json["hybrid"] as? Bool { cfg.hybridDirty = d }
                    if let p = json["placement"] as? String { cfg.placement = p }
                    if let tr = json["transport"] as? String { cfg.transport = tr.lowercased() }
                    if let ho = json["host"] as? String { cfg.host = ho.trimmingCharacters(in: .whitespacesAndNewlines) }
                }
            case "set_wifi":
                let ssid = (json["ssid"] as? String) ?? ""
                let pwd = (json["password"] as? String) ?? ""
                sendWifiProvisioning(ssid: ssid, password: pwd)
            case "force_keyframe":
                stateLock.lock()
                requestFullFrameLocked()
                stateLock.unlock()
            default:
                break
            }
        }
    }

    private func stopAll() {
        removeWakeObservers()
        teardownVirtualDisplaySync()
        stateLock.lock()
        let link = usbLink
        usbLink = nil
        connectedSerial = ""
        connectedTransport = "none"
        connectedHost = ""
        usbReadGeneration += 1
        framePending = false
        stateLock.unlock()

        lifecycleQueue.sync {}
        if let link = link {
            sendQueue.sync {}
            usbReadGroup.wait()
            md_usb_close(link)
        }
    }
}

// MARK: - CLI Entrypoint

func printDevicesAndExit() -> Never {
    var list = [md_usb_device_info_t](repeating: md_usb_device_info_t(), count: 16)
    let count = Int(md_usb_list_devices(&list, 16))
    var items: [[String: Any]] = []
    for i in 0..<count {
        var dev = list[i]
        let serial = withUnsafePointer(to: &dev.serial) {
            $0.withMemoryRebound(to: CChar.self, capacity: 64) { String(cString: $0) }
        }
        let product = withUnsafePointer(to: &dev.product) {
            $0.withMemoryRebound(to: CChar.self, capacity: 64) { String(cString: $0) }
        }
        items.append([
            "transport": "usb",
            "vid": String(format: "0x%04X", dev.vid),
            "pid": String(format: "0x%04X", dev.pid),
            "bus": Int(dev.bus),
            "address": Int(dev.address),
            "serial": serial,
            "product": product,
        ])
    }

    var wifiList = [md_wifi_device_info_t](repeating: md_wifi_device_info_t(), count: 16)
    let wCount = Int(md_wifi_discover(&wifiList, 16, 250))
    for i in 0..<wCount {
        var w = wifiList[i]
        let serial = withUnsafePointer(to: &w.serial) {
            $0.withMemoryRebound(to: CChar.self, capacity: 64) { String(cString: $0) }
        }
        let ip = withUnsafePointer(to: &w.ip) {
            $0.withMemoryRebound(to: CChar.self, capacity: 46) { String(cString: $0) }
        }
        items.append([
            "transport": "wifi",
            "serial": serial,
            "ip": ip,
            "port": Int(w.port),
            "rssi": Int(w.rssi),
            "usb_online": w.usb_online,
            "product": "Sila Mac Display (Wi-Fi)",
        ])
    }
    emitter.emit(["event": "devices", "devices": items])
    exit(0)
}

func provisionWifiAndExit(serial: String, host: String, ssid: String, password: String) -> Never {
    var link: OpaquePointer?
    if !host.isEmpty {
        link = host.withCString { md_tcp_open($0, UInt16(MD_WIFI_TCP_PORT), 1500) }
    } else {
        var serialBuf = [CChar](repeating: 0, count: 64)
        let pref = serial.isEmpty ? nil : serial
        link = md_usb_open(pref, &serialBuf, serialBuf.count)
    }
    guard let activeLink = link else {
        emitter.emit(["event": "wifi_saved", "ok": false, "message": "未发现可用的 Mac 副屏设备"])
        exit(1)
    }
    defer { md_usb_close(activeLink) }
    let sent = ssid.withCString { sPtr in
        password.withCString { pPtr in
            md_usb_send_wifi(activeLink, sPtr, pPtr)
        }
    }
    guard sent else {
        emitter.emit(["event": "wifi_saved", "ok": false, "message": "发送 Wi-Fi 配置失败"])
        exit(1)
    }
    var evt = md_smdp_evt_t()
    var confirmed = false
    var statusCode: UInt16 = 1
    for _ in 0..<15 {
        let rc = md_usb_read_event(activeLink, &evt, 150)
        if rc < 0 { break }
        if rc == 1 && evt.type == MD_EVT_ACK && evt.flags == 3 {
            confirmed = true
            statusCode = evt.v1
            break
        }
    }
    let ok = confirmed && statusCode == 0
    emitter.emit(["event": "wifi_saved", "ok": ok, "ssid": ssid])
    exit(ok ? 0 : 1)
}

func parseArgs() -> BridgeConfig {
    var cfg = BridgeConfig()
    var provisionWifi = false
    var wifiSsid = ""
    var wifiPassword = ""
    let args = CommandLine.arguments
    var i = 1
    while i < args.count {
        let a = args[i]
        func nextVal() -> String? {
            guard i + 1 < args.count else { return nil }
            i += 1
            return args[i]
        }
        switch a {
        case "--list-devices":
            printDevicesAndExit()
        case "--serial":
            cfg.serial = nextVal() ?? ""
        case "--transport":
            if let v = nextVal() { cfg.transport = v.lowercased() }
        case "--host":
            cfg.host = (nextVal() ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        case "--set-wifi-ssid":
            provisionWifi = true
            wifiSsid = nextVal() ?? ""
        case "--set-wifi-password":
            wifiPassword = nextVal() ?? ""
        case "--fps":
            if let v = nextVal().flatMap(Int.init) { cfg.fps = max(15, min(60, v)) }
        case "--quality":
            if let v = nextVal().flatMap(Int.init) { cfg.quality = max(40, min(95, v)) }
        case "--brightness":
            if let v = nextVal().flatMap(Int.init) { cfg.brightness = max(0, min(100, v)) }
        case "--rotation":
            if let v = nextVal().flatMap(Int.init) { cfg.rotation = normalizeRotation(v) }
        case "--orientation":
            if let v = nextVal().flatMap(Int.init) { cfg.rotation = (v != 0) ? 180 : 0 }
        case "--touch":
            if let v = nextVal() { cfg.touchEnabled = (v != "0" && v.lowercased() != "false") }
        case "--hidpi":
            if let v = nextVal() { cfg.hiDPI = (v == "1" || v.lowercased() == "true") }
        case "--hybrid":
            if let v = nextVal() { cfg.hybridDirty = (v != "0" && v.lowercased() != "false") }
        case "--virtual-only":
            cfg.virtualOnly = true
        case "--standby":
            if let v = nextVal().flatMap(Int.init) { cfg.standbyTimeout = max(1, min(60, v)) }
        case "--placement":
            if let v = nextVal() { cfg.placement = v }
        default:
            break
        }
        i += 1
    }
    if provisionWifi {
        provisionWifiAndExit(serial: cfg.serial, host: cfg.host, ssid: wifiSsid, password: wifiPassword)
    }
    return cfg
}

let bridgeConfig = parseArgs()
let app = NSApplication.shared
app.setActivationPolicy(.accessory)

let controller = MacDisplayController(config: bridgeConfig)

// Listen to macOS System Settings display reconfiguration events (e.g. Rotation changes)
let displayReconfigCB: CGDisplayReconfigurationCallBack = { _, flags, userInfo in
    guard let userInfo = userInfo else { return }
    if flags.contains(.beginConfigurationFlag) { return }
    let ctrl = Unmanaged<MacDisplayController>.fromOpaque(userInfo).takeUnretainedValue()
    DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) {
        ctrl.syncSystemDisplayRotationIfNeeded()
    }
}
CGDisplayRegisterReconfigurationCallback(displayReconfigCB, Unmanaged.passUnretained(controller).toOpaque())

signal(SIGINT, SIG_IGN)
signal(SIGTERM, SIG_IGN)

let sigIntSrc = DispatchSource.makeSignalSource(signal: SIGINT, queue: .global())
sigIntSrc.setEventHandler {
    controller.requestStop()
}
sigIntSrc.resume()

let sigTermSrc = DispatchSource.makeSignalSource(signal: SIGTERM, queue: .global())
sigTermSrc.setEventHandler {
    controller.requestStop()
}
sigTermSrc.resume()

emitter.log("MacDisplayBridge started (1280x452, fps=\(bridgeConfig.fps), q=\(bridgeConfig.quality), touch=\(bridgeConfig.touchEnabled))")
DispatchQueue.global(qos: .userInitiated).async {
    controller.run()
    DispatchQueue.main.async {
        NSApplication.shared.terminate(nil)
    }
}
app.run()
