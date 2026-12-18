// Squish Viewer: opens .sqi files (view, zoom, export PNG) and converts other images to .sqi.
import AppKit
import UniformTypeIdentifiers

let sqiType = UTType(exportedAs: "io.github.gregx73.squish.sqi", conformingTo: .image)

func formatBytes(_ n: Int) -> String { ByteCountFormatter.string(fromByteCount: Int64(n), countStyle: .file) }

// MARK: - Drop target root view

final class DropView: NSView {
    var onDrop: (([URL]) -> Void)?
    override init(frame: NSRect) { super.init(frame: frame); registerForDraggedTypes([.fileURL]) }
    required init?(coder: NSCoder) { fatalError() }
    override func draggingEntered(_ sender: NSDraggingInfo) -> NSDragOperation { .copy }
    override func performDragOperation(_ sender: NSDraggingInfo) -> Bool {
        let urls = sender.draggingPasteboard.readObjects(forClasses: [NSURL.self]) as? [URL] ?? []
        onDrop?(urls)
        return !urls.isEmpty
    }
}

// MARK: - One window per file

final class ImageWindowController: NSWindowController, NSWindowDelegate {
    let url: URL
    let isSqi: Bool
    private var source: CGImage!            // pixels shown as "original"
    private var sqiInfo: SquishInfo?        // set when the file is a .sqi
    private var sqiBytes = 0
    private var loading = false             // source is only the preview: the full image is being decoded
    private let scroll = NSScrollView()
    private let imageView = NSImageView()
    // encoder controls (non-.sqi files only)
    private let slider = NSSlider(value: 85, minValue: 1, maxValue: 100, target: nil, action: nil)
    private let qualityLabel = NSTextField(labelWithString: "Quality 85")
    private let losslessBox = NSButton(checkboxWithTitle: "Lossless", target: nil, action: nil)
    private let showResultBox = NSButton(checkboxWithTitle: "Show Squish result", target: nil, action: nil)
    private let status = NSTextField(labelWithString: "")
    private let saveButton = NSButton(title: "Save as .sqi…", target: nil, action: nil)
    private var generation = 0
    private var pending: DispatchWorkItem?
    private var encoded: (data: Data, quality: Int, lossless: Bool, preview: CGImage)?

    init(url: URL) throws {
        self.url = url
        isSqi = url.pathExtension.lowercased() == "sqi"
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 900, height: 700),
                              styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        super.init(window: window)
        window.delegate = self
        window.isReleasedWhenClosed = false
        if isSqi {
            let data = try Data(contentsOf: url)
            let info = try Squish.info(data)
            sqiInfo = info; sqiBytes = data.count
            if let small = Squish.preview(data) { source = small; loading = true; finishLoading(data) }   // show it while the rest decodes
            else { source = try Squish.decode(data).0 }
        } else {
            source = try Squish.loadImage(url)
        }
        buildUI()
        updateTitle()
        show(source)
        sizeWindowToImage()
        if !isSqi { scheduleEncode(delay: 0) }
    }
    required init?(coder: NSCoder) { fatalError() }

    private func buildUI() {
        let root = DropView()
        root.onDrop = { urls in (NSApp.delegate as? AppDelegate)?.open(urls) }
        scroll.hasVerticalScroller = true; scroll.hasHorizontalScroller = true
        scroll.allowsMagnification = true; scroll.minMagnification = 0.02; scroll.maxMagnification = 32
        scroll.backgroundColor = .underPageBackgroundColor
        imageView.imageScaling = .scaleAxesIndependently
        scroll.documentView = imageView
        scroll.translatesAutoresizingMaskIntoConstraints = false
        root.addSubview(scroll)
        var constraints = [scroll.topAnchor.constraint(equalTo: root.topAnchor),
                           scroll.leadingAnchor.constraint(equalTo: root.leadingAnchor),
                           scroll.trailingAnchor.constraint(equalTo: root.trailingAnchor)]
        if isSqi {
            constraints.append(scroll.bottomAnchor.constraint(equalTo: root.bottomAnchor))
        } else {
            slider.target = self; slider.action = #selector(controlsChanged); slider.isContinuous = true
            losslessBox.target = self; losslessBox.action = #selector(controlsChanged)
            showResultBox.target = self; showResultBox.action = #selector(toggleResult)
            saveButton.target = self; saveButton.action = #selector(saveSqi(_:))
            qualityLabel.font = .monospacedDigitSystemFont(ofSize: NSFont.systemFontSize, weight: .regular)
            status.font = .monospacedDigitSystemFont(ofSize: NSFont.systemFontSize, weight: .regular)
            status.lineBreakMode = .byTruncatingTail
            status.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
            slider.widthAnchor.constraint(equalToConstant: 180).isActive = true
            let bar = NSStackView(views: [qualityLabel, slider, losslessBox, showResultBox, status, saveButton])
            bar.orientation = .horizontal; bar.spacing = 12; bar.edgeInsets = NSEdgeInsets(top: 8, left: 12, bottom: 8, right: 12)
            bar.setHuggingPriority(.defaultHigh, for: .vertical)
            bar.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(bar)
            constraints += [bar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
                            bar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
                            bar.bottomAnchor.constraint(equalTo: root.bottomAnchor),
                            scroll.bottomAnchor.constraint(equalTo: bar.topAnchor)]
        }
        NSLayoutConstraint.activate(constraints)
        window?.contentView = root
    }

    private func finishLoading(_ data: Data) {
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let result = Result { try Squish.decode(data).0 }
            DispatchQueue.main.async {
                guard let self else { return }
                switch result {
                case .success(let img): self.source = img; self.loading = false; self.show(img); self.updateTitle()
                case .failure(let e): if let w = self.window { NSAlert(error: e).beginSheetModal(for: w) { _ in self.close() } }
                }
            }
        }
    }

    /// Size in pixels of the full image, also while only its preview is shown.
    private var fullSize: NSSize { NSSize(width: sqiInfo?.width ?? source.width, height: sqiInfo?.height ?? source.height) }

    private func show(_ img: CGImage) {
        imageView.image = NSImage(cgImage: img, size: fullSize)
        imageView.frame = NSRect(origin: .zero, size: fullSize)
    }

    private func sizeWindowToImage() {
        guard let window, let screen = window.screen ?? NSScreen.main else { return }
        let vis = screen.visibleFrame, extra: CGFloat = isSqi ? 0 : 44
        let full = fullSize, w = min(full.width, vis.width * 0.85), h = min(full.height, vis.height * 0.85 - extra)
        let s = min(w / full.width, h / full.height, 1)
        window.setContentSize(NSSize(width: max(560, full.width * s), height: max(300, full.height * s + extra)))
        window.center()
        DispatchQueue.main.async { self.zoomToFit(nil) }
    }

    private func updateTitle() {
        let dims = "\(Int(fullSize.width))×\(Int(fullSize.height))" + (loading ? " · loading full image…" : "")
        if let i = sqiInfo {
            let bpp = Double(sqiBytes * 8) / Double(i.width * i.height)
            window?.title = "\(url.lastPathComponent) — \(dims) · \(i.summary) · \(i.format) · \(formatBytes(sqiBytes)) · \(String(format: "%.2f", bpp)) bpp"
        } else {
            window?.title = "\(url.lastPathComponent) — \(dims)"
        }
        window?.representedURL = url
    }

    // MARK: encoding (background, newest request wins)

    @objc private func controlsChanged() {
        slider.isEnabled = losslessBox.state == .off
        qualityLabel.stringValue = losslessBox.state == .on ? "Quality —" : "Quality \(slider.integerValue)"
        scheduleEncode(delay: 0.3)
    }

    private var params: (Int, Bool) { (slider.integerValue, losslessBox.state == .on) }

    private func scheduleEncode(delay: Double) {
        pending?.cancel()
        generation += 1
        let gen = generation, (q, ll) = params, img = source!
        status.stringValue = "encoding…"
        let work = DispatchWorkItem { [weak self] in
            let start = Date()
            let result = Result { () throws -> (Data, CGImage) in
                let d = try Squish.encode(img, quality: q, lossless: ll)
                return (d, try Squish.decode(d).0)
            }
            let ms = Int(Date().timeIntervalSince(start) * 1000)
            DispatchQueue.main.async {
                guard let self, gen == self.generation else { return }  // stale
                switch result {
                case .success(let (data, preview)):
                    self.encoded = (data, q, ll, preview)
                    let info = try? Squish.info(data)
                    let bpp = Double(data.count * 8) / Double(img.width * img.height)
                    let note = (!ll && info?.lossless == true) ? " (lossless was smaller)" : ""
                    self.status.stringValue = "→ \(formatBytes(data.count)) · \(info?.summary ?? "")\(note) · \(info?.format ?? "") · \(String(format: "%.2f", bpp)) bpp · \(ms) ms"
                    if self.showResultBox.state == .on { self.show(preview) }
                case .failure(let e):
                    self.status.stringValue = "error: \(e.localizedDescription)"
                }
            }
        }
        pending = work
        DispatchQueue.global(qos: .userInitiated).asyncAfter(deadline: .now() + delay, execute: work)
    }

    @objc private func toggleResult() {
        if showResultBox.state == .on, let e = encoded { show(e.preview) } else { show(source) }
    }

    // MARK: menu actions (reached through the responder chain)

    @objc func saveSqi(_ sender: Any?) {
        guard !isSqi, let window else { return NSSound.beep() }
        let (q, ll) = params
        let data: Data
        do {
            if let e = encoded, e.quality == q, e.lossless == ll { data = e.data } else { data = try Squish.encode(source, quality: q, lossless: ll) }
        } catch { return NSAlert(error: error).beginSheetModal(for: window) }
        let panel = NSSavePanel()
        panel.allowedContentTypes = [sqiType]
        panel.directoryURL = url.deletingLastPathComponent()
        panel.nameFieldStringValue = url.deletingPathExtension().lastPathComponent + ".sqi"
        panel.beginSheetModal(for: window) { resp in
            guard resp == .OK, let dest = panel.url else { return }
            do { try data.write(to: dest, options: .atomic) } catch { NSAlert(error: error).beginSheetModal(for: window) }
        }
    }

    @objc func exportPNG(_ sender: Any?) {
        guard let window, !loading else { return NSSound.beep() }
        let img = (!isSqi && showResultBox.state == .on) ? (encoded?.preview ?? source!) : source!
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.png]
        panel.directoryURL = url.deletingLastPathComponent()
        panel.nameFieldStringValue = url.deletingPathExtension().lastPathComponent + ".png"
        panel.beginSheetModal(for: window) { resp in
            guard resp == .OK, let dest = panel.url else { return }
            do {
                guard let png = Squish.pngData(img) else { throw SquishError.unreadable }
                try png.write(to: dest, options: .atomic)
            } catch { NSAlert(error: error).beginSheetModal(for: window) }
        }
    }

    @objc func zoomIn(_ sender: Any?) { scroll.animator().magnification = min(scroll.maxMagnification, scroll.magnification * 1.5) }
    @objc func zoomOut(_ sender: Any?) { scroll.animator().magnification = max(scroll.minMagnification, scroll.magnification / 1.5) }
    @objc func zoomToFit(_ sender: Any?) { scroll.magnify(toFit: imageView.frame) }
    @objc func actualSize(_ sender: Any?) {
        // 1 image pixel = 1 screen pixel
        scroll.magnification = 1 / (window?.backingScaleFactor ?? 1)
    }

    func windowWillClose(_ notification: Notification) {
        pending?.cancel()
        (NSApp.delegate as? AppDelegate)?.closed(self)
    }
}

// MARK: - App

final class AppDelegate: NSObject, NSApplicationDelegate {
    private var controllers: [ImageWindowController] = []
    private var openedAtLaunch = false

    func applicationDidFinishLaunching(_ notification: Notification) {
        NSApp.mainMenu = buildMenu()
        DispatchQueue.main.async { if !self.openedAtLaunch && self.controllers.isEmpty { self.openDocument(nil) } }
    }

    func application(_ application: NSApplication, open urls: [URL]) { openedAtLaunch = true; open(urls) }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows: Bool) -> Bool {
        if !hasVisibleWindows { openDocument(nil) }
        return true
    }

    func open(_ urls: [URL]) {
        for url in urls {
            if let c = controllers.first(where: { $0.url == url }) { c.showWindow(nil); continue }
            do {
                let c = try ImageWindowController(url: url)
                controllers.append(c)
                c.showWindow(nil)
                NSDocumentController.shared.noteNewRecentDocumentURL(url)
            } catch {
                let alert = NSAlert(error: error)
                alert.messageText = "Couldn’t open “\(url.lastPathComponent)”"
                alert.informativeText = error.localizedDescription
                alert.runModal()
            }
        }
    }

    func closed(_ c: ImageWindowController) { controllers.removeAll { $0 === c } }

    @objc func openDocument(_ sender: Any?) {
        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = true
        panel.allowedContentTypes = [sqiType, .image, .pdf]
        if panel.runModal() == .OK { open(panel.urls) }
    }

    private func buildMenu() -> NSMenu {
        let main = NSMenu()
        func submenu(_ title: String, _ items: [NSMenuItem]) {
            let m = NSMenu(title: title); items.forEach(m.addItem)
            let it = NSMenuItem(title: title, action: nil, keyEquivalent: ""); it.submenu = m; main.addItem(it)
        }
        func item(_ t: String, _ a: Selector?, _ k: String, _ mods: NSEvent.ModifierFlags = .command) -> NSMenuItem {
            let i = NSMenuItem(title: t, action: a, keyEquivalent: k); i.keyEquivalentModifierMask = mods; return i
        }
        submenu("Squish Viewer", [
            item("About Squish Viewer", #selector(NSApplication.orderFrontStandardAboutPanel(_:)), ""),
            .separator(),
            item("Hide Squish Viewer", #selector(NSApplication.hide(_:)), "h"),
            item("Quit Squish Viewer", #selector(NSApplication.terminate(_:)), "q"),
        ])
        submenu("File", [
            item("Open…", #selector(openDocument(_:)), "o"),
            .separator(),
            item("Save as .sqi…", #selector(ImageWindowController.saveSqi(_:)), "s"),
            item("Export as PNG…", #selector(ImageWindowController.exportPNG(_:)), "e"),
            .separator(),
            item("Close", #selector(NSWindow.performClose(_:)), "w"),
        ])
        submenu("View", [
            item("Zoom In", #selector(ImageWindowController.zoomIn(_:)), "+"),
            item("Zoom Out", #selector(ImageWindowController.zoomOut(_:)), "-"),
            item("Zoom to Fit", #selector(ImageWindowController.zoomToFit(_:)), "0"),
            item("Actual Size", #selector(ImageWindowController.actualSize(_:)), "1"),
        ])
        submenu("Window", [
            item("Minimize", #selector(NSWindow.performMiniaturize(_:)), "m"),
        ])
        return main
    }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.regular)
app.run()
