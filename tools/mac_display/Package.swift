// swift-tools-version: 5.9
import PackageDescription
import Foundation

func brewPrefix(_ formula: String) -> String {
    let candidates = [
        "/opt/homebrew/opt/\(formula)",
        "/usr/local/opt/\(formula)",
    ]
    for path in candidates where FileManager.default.fileExists(atPath: path) {
        return path
    }
    return "/opt/homebrew/opt/\(formula)"
}

// Local source builds for Macs where Homebrew bottles target a newer OS.
let compat = URL(fileURLWithPath: #filePath).deletingLastPathComponent()
    .appendingPathComponent(".build/compat13").path
let useCompat = ["libusb-1.0.a", "libturbojpeg.a"].allSatisfy {
    FileManager.default.fileExists(atPath: "\(compat)/lib/\($0)")
}
let libusbPrefix = useCompat ? compat : brewPrefix("libusb")
let turbojpegPrefix = useCompat ? compat : brewPrefix("jpeg-turbo")

let package = Package(
    name: "MacDisplayBridge",
    platforms: [
        .macOS(.v13),
    ],
    products: [
        .executable(name: "MacDisplayBridge", targets: ["MacDisplayBridge"]),
    ],
    targets: [
        .target(
            name: "CVirtualDisplay",
            path: "Sources/CVirtualDisplay",
            publicHeadersPath: "include",
            cSettings: [
                .unsafeFlags([
                    "-I\(libusbPrefix)/include/libusb-1.0",
                    "-I\(turbojpegPrefix)/include",
                ]),
            ],
            linkerSettings: [
                .linkedFramework("CoreGraphics"),
                .linkedFramework("Foundation"),
                .linkedFramework("IOKit"),
                .linkedFramework("Security"),
                .linkedFramework("CoreFoundation"),
                .unsafeFlags(useCompat ? [
                    "\(compat)/lib/libusb-1.0.a",
                    "\(compat)/lib/libturbojpeg.a",
                ] : [
                    "-L\(libusbPrefix)/lib",
                    "-L\(turbojpegPrefix)/lib",
                    "-lusb-1.0",
                    "-lturbojpeg",
                    "-Xlinker", "-rpath", "-Xlinker", "\(libusbPrefix)/lib",
                    "-Xlinker", "-rpath", "-Xlinker", "\(turbojpegPrefix)/lib",
                ]),
            ]
        ),
        .executableTarget(
            name: "MacDisplayBridge",
            dependencies: ["CVirtualDisplay"],
            path: "Sources/MacDisplayBridge",
            linkerSettings: [
                .linkedFramework("CoreGraphics"),
                .linkedFramework("ScreenCaptureKit"),
                .linkedFramework("CoreMedia"),
                .linkedFramework("CoreVideo"),
                .linkedFramework("ApplicationServices"),
                .linkedFramework("AppKit"),
            ]
        ),
    ]
)
