// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "GDmusic",
    platforms: [
        .macOS(.v13)
    ],
    products: [
        .library(name: "GDmusicCore", targets: ["GDmusicCore"]),
        .executable(name: "GDmusic", targets: ["GDmusicMac"])
    ],
    targets: [
        .target(
            name: "GDmusicCore",
            path: "Sources/GDmusicCore"
        ),
        .executableTarget(
            name: "GDmusicMac",
            dependencies: ["GDmusicCore"],
            path: "Sources/GDmusicMac"
        ),
        .testTarget(
            name: "GDmusicCoreTests",
            dependencies: ["GDmusicCore"],
            path: "Tests/GDmusicCoreTests"
        )
    ]
)
