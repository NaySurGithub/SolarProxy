// swift-tools-version: 6.0

import Foundation
import PackageDescription

let repositoryRoot = URL(fileURLWithPath: #filePath)
    .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent().path
let engineDirectory = ProcessInfo.processInfo.environment["SOLAR_ENGINE_DIR"] ?? "\(repositoryRoot)/build/gui"

let package = Package(
    name: "SolarGUI",
    platforms: [.macOS(.v14)],
    dependencies: [
        .package(url: "https://github.com/stackotter/swift-cross-ui", .upToNextMinor(from: "0.9.0")),
        .package(url: "https://github.com/stackotter/swift-image-formats", .upToNextMinor(from: "0.5.0")),
    ],
    targets: [
        .target(
            name: "CSolarEngine",
            linkerSettings: [
                .linkedLibrary("solarengine"),
                .unsafeFlags(["-L\(engineDirectory)"]),
                .linkedLibrary("c++", .when(platforms: [.macOS])),
                .linkedLibrary("z", .when(platforms: [.macOS, .linux])),
                .linkedLibrary("stdc++", .when(platforms: [.linux])),
                .linkedLibrary("pthread", .when(platforms: [.linux])),
                .linkedLibrary("dl", .when(platforms: [.linux])),
                .linkedLibrary("ws2_32", .when(platforms: [.windows])),
                .linkedLibrary("crypt32", .when(platforms: [.windows])),
                .linkedLibrary("bcrypt", .when(platforms: [.windows])),
                .linkedLibrary("iphlpapi", .when(platforms: [.windows])),
                .linkedLibrary("advapi32", .when(platforms: [.windows])),
                .linkedLibrary("user32", .when(platforms: [.windows])),
                .linkedFramework("Security", .when(platforms: [.macOS])),
                .linkedFramework("CoreFoundation", .when(platforms: [.macOS])),
            ]
        ),
        .executableTarget(
            name: "Solar",
            dependencies: [
                "CSolarEngine",
                .product(name: "SwiftCrossUI", package: "swift-cross-ui"),
                .product(name: "DefaultBackend", package: "swift-cross-ui"),
                .product(name: "ImageFormats", package: "swift-image-formats"),
            ],
            swiftSettings: [.swiftLanguageMode(.v5)]
        ),
    ]
)
