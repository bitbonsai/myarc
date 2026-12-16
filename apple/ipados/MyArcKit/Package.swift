// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "MyArcKit",
    platforms: [.iOS(.v17)],
    products: [
        .library(name: "MyArcCoreFFI", targets: ["MyArcCoreFFI"]),
        .library(name: "MyArcStorage", targets: ["MyArcStorage"]),
        .library(name: "MyArcWebEngine", targets: ["MyArcWebEngine"]),
        .library(name: "MyArcFeatures", targets: ["MyArcFeatures"]),
    ],
    targets: [
        .binaryTarget(name: "MyArcCoreBinary", path: "../Frameworks/MyArcCore.xcframework"),
        .target(name: "MyArcCoreFFI", dependencies: ["MyArcCoreBinary"]),
        .target(name: "MyArcStorage", dependencies: ["MyArcCoreFFI"]),
        .target(
            name: "MyArcWebEngine",
            dependencies: ["MyArcCoreFFI", "MyArcStorage"],
            resources: [.process("Resources")]
        ),
        .target(name: "MyArcFeatures", dependencies: ["MyArcCoreFFI", "MyArcStorage", "MyArcWebEngine"]),
        .testTarget(name: "MyArcCoreFFITests", dependencies: ["MyArcCoreFFI"]),
    ]
)
