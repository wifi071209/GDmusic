import Foundation

enum FLACTranscoder {
    static func transcode(data: Data, sourceExt: String) throws -> Data {
        if Task.isCancelled {
            throw GDError.cancelled
        }

        let fileManager = FileManager.default
        let directory = fileManager.temporaryDirectory
            .appendingPathComponent("gdmusic-transcode-\(UUID().uuidString)", isDirectory: true)
        try fileManager.createDirectory(at: directory, withIntermediateDirectories: true, attributes: nil)
        defer {
            try? fileManager.removeItem(at: directory)
        }

        let rawExtension = sourceExt.trimmingCharacters(in: CharacterSet(charactersIn: "."))
        let safeExtension = rawExtension.isEmpty ? "bin" : rawExtension
        let inputURL = directory.appendingPathComponent("input.\(safeExtension)")
        let outputURL = directory.appendingPathComponent("output.flac")
        try data.write(to: inputURL, options: .atomic)

        guard fileManager.isExecutableFile(atPath: "/usr/bin/afconvert") else {
            throw GDError(kind: .transcode, message: "系统缺少 afconvert")
        }

        let attempts: [[String]] = [
            ["-f", "flac", "-d", "flac", "-q", "127", inputURL.path, outputURL.path],
            ["-f", "flac", inputURL.path, outputURL.path]
        ]
        var lastError = "Core Audio 无法转换该音频格式"

        for arguments in attempts {
            if Task.isCancelled {
                throw GDError.cancelled
            }
            try? fileManager.removeItem(at: outputURL)

            let process = Process()
            process.executableURL = URL(fileURLWithPath: "/usr/bin/afconvert")
            process.arguments = arguments
            process.standardOutput = FileHandle.nullDevice
            process.standardError = FileHandle.nullDevice

            do {
                try process.run()
                process.waitUntilExit()
            } catch {
                lastError = "无法启动 afconvert：\(error.localizedDescription)"
                continue
            }

            if process.terminationStatus == 0,
               let output = try? Data(contentsOf: outputURL),
               output.count > 4,
               Array(output.prefix(4)) == [0x66, 0x4C, 0x61, 0x43] {
                return output
            }
            lastError = "afconvert 转换失败（退出码 \(process.terminationStatus)）"
        }

        throw GDError(kind: .transcode, message: lastError)
    }
}
