import Foundation

public enum AudioFormatDetector {
    public static func detectFromURL(_ urlString: String, bitrate: Int) -> DetectedAudioFormat {
        var path = urlString
        if let query = path.firstIndex(of: "?") {
            path = String(path[..<query])
        }
        if let fragment = path.firstIndex(of: "#") {
            path = String(path[..<fragment])
        }

        if let dot = path.lastIndex(of: ".") {
            let ext = String(path[path.index(after: dot)...]).lowercased()
            if ext.count <= 6 {
                switch ext {
                case "mp3":
                    return DetectedAudioFormat(ext: ".mp3", isLossless: false, isPlayable: true, recognizedByData: false)
                case "flac":
                    return DetectedAudioFormat(ext: ".flac", isLossless: true, isPlayable: true, recognizedByData: false)
                case "ape", "wav":
                    return DetectedAudioFormat(ext: "." + ext, isLossless: true, isPlayable: true, recognizedByData: false)
                case "m4a", "aac", "ogg", "opus", "webm", "wma":
                    return DetectedAudioFormat(ext: "." + ext, isLossless: false, isPlayable: true, recognizedByData: false)
                case "mp4":
                    return DetectedAudioFormat(ext: ".m4a", isLossless: false, isPlayable: true, recognizedByData: false)
                default:
                    break
                }
            }
        }

        let lossless = bitrate >= 740
        return DetectedAudioFormat(
            ext: lossless ? ".flac" : ".mp3",
            isLossless: lossless,
            isPlayable: true,
            recognizedByData: false
        )
    }

    public static func detectFromData(_ data: Data) -> DetectedAudioFormat? {
        guard data.count >= 2 else {
            return nil
        }

        if hasASCII(data, offset: 0, "fLaC") {
            return DetectedAudioFormat(ext: ".flac", isLossless: true, isPlayable: true, recognizedByData: true)
        }
        if data.count >= 12 && hasASCII(data, offset: 4, "ftyp") {
            return DetectedAudioFormat(ext: ".m4a", isLossless: false, isPlayable: true, recognizedByData: true)
        }
        if data.count >= 12 && hasASCII(data, offset: 0, "RIFF") && hasASCII(data, offset: 8, "WAVE") {
            return DetectedAudioFormat(ext: ".wav", isLossless: true, isPlayable: true, recognizedByData: true)
        }
        if hasASCII(data, offset: 0, "OggS") {
            return DetectedAudioFormat(ext: ".ogg", isLossless: false, isPlayable: true, recognizedByData: true)
        }
        if data.count >= 4 && byte(data, 0) == 0x1A && byte(data, 1) == 0x45 && byte(data, 2) == 0xDF && byte(data, 3) == 0xA3 {
            return DetectedAudioFormat(ext: ".webm", isLossless: false, isPlayable: true, recognizedByData: true)
        }
        if data.count >= 16 && byte(data, 0) == 0x30 && byte(data, 1) == 0x26 && byte(data, 2) == 0xB2 && byte(data, 3) == 0x75 {
            return DetectedAudioFormat(ext: ".wma", isLossless: false, isPlayable: true, recognizedByData: true)
        }
        if hasASCII(data, offset: 0, "MAC ") {
            return DetectedAudioFormat(ext: ".ape", isLossless: true, isPlayable: true, recognizedByData: true)
        }

        let b0 = byte(data, 0)
        let b1 = byte(data, 1)
        if b0 == 0xFF && (b1 & 0xF6) == 0xF0 {
            return DetectedAudioFormat(ext: ".aac", isLossless: false, isPlayable: true, recognizedByData: true)
        }
        if b0 == 0xFF && (b1 & 0xE0) == 0xE0 && ((b1 >> 1) & 0x03) != 0 {
            return DetectedAudioFormat(ext: ".mp3", isLossless: false, isPlayable: true, recognizedByData: true)
        }

        return nil
    }

    public static func stripExistingID3(_ data: Data) -> Data {
        guard data.count >= 10 && hasASCII(data, offset: 0, "ID3") else {
            return data
        }

        let size = (Int(byte(data, 6)) << 21) |
            (Int(byte(data, 7)) << 14) |
            (Int(byte(data, 8)) << 7) |
            Int(byte(data, 9))
        let total = 10 + size
        guard total <= data.count else {
            return data
        }
        return Data(data[(data.startIndex + total)...])
    }

    public static func detectCoverImage(_ data: Data) -> CoverImageInfo? {
        guard data.count >= 4 else {
            return nil
        }

        if data.count >= 26 &&
            byte(data, 0) == 0x89 &&
            hasASCII(data, offset: 1, "PNG") &&
            byte(data, 4) == 0x0D && byte(data, 5) == 0x0A &&
            byte(data, 6) == 0x1A && byte(data, 7) == 0x0A {
            let width = readBE32(data, offset: 16)
            let height = readBE32(data, offset: 20)
            let bitDepth = UInt32(byte(data, 24))
            let colorType = byte(data, 25)
            var channels: UInt32 = 1
            if colorType == 2 {
                channels = 3
            } else if colorType == 4 {
                channels = 2
            } else if colorType == 6 {
                channels = 4
            }
            var depth = bitDepth * channels
            if depth == 0 {
                depth = 24
            }
            return CoverImageInfo(mime: "image/png", width: width, height: height, depth: depth)
        }

        if byte(data, 0) == 0xFF && byte(data, 1) == 0xD8 {
            var width: UInt32 = 0
            var height: UInt32 = 0
            var depth: UInt32 = 0
            var pos = 2
            while pos + 3 < data.count {
                while pos < data.count && byte(data, pos) != 0xFF {
                    pos += 1
                }
                while pos < data.count && byte(data, pos) == 0xFF {
                    pos += 1
                }
                if pos >= data.count {
                    break
                }

                let marker = byte(data, pos)
                pos += 1
                if marker == 0xD8 || marker == 0xD9 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7) {
                    continue
                }
                if marker == 0xDA {
                    break
                }
                if pos + 2 > data.count {
                    break
                }

                let segmentLength = Int(readBE16(data, offset: pos))
                if segmentLength < 2 || pos + segmentLength > data.count {
                    break
                }

                let isSOF = (marker >= 0xC0 && marker <= 0xC3) ||
                    (marker >= 0xC5 && marker <= 0xC7) ||
                    (marker >= 0xC9 && marker <= 0xCB) ||
                    (marker >= 0xCD && marker <= 0xCF)
                if isSOF && segmentLength >= 8 {
                    height = UInt32(readBE16(data, offset: pos + 3))
                    width = UInt32(readBE16(data, offset: pos + 5))
                    depth = UInt32(byte(data, pos + 7)) * 8
                    break
                }
                pos += segmentLength
            }
            return CoverImageInfo(mime: "image/jpeg", width: width, height: height, depth: depth)
        }

        if data.count >= 10 && (hasASCII(data, offset: 0, "GIF87a") || hasASCII(data, offset: 0, "GIF89a")) {
            let width = UInt32(byte(data, 6)) | (UInt32(byte(data, 7)) << 8)
            let height = UInt32(byte(data, 8)) | (UInt32(byte(data, 9)) << 8)
            return CoverImageInfo(mime: "image/gif", width: width, height: height, depth: 24)
        }

        if data.count >= 12 && hasASCII(data, offset: 0, "RIFF") && hasASCII(data, offset: 8, "WEBP") {
            var width: UInt32 = 0
            var height: UInt32 = 0
            var depth: UInt32 = 0
            if data.count >= 30 && hasASCII(data, offset: 12, "VP8X") {
                width = 1 + (UInt32(byte(data, 24)) | (UInt32(byte(data, 25)) << 8) | (UInt32(byte(data, 26)) << 16))
                height = 1 + (UInt32(byte(data, 27)) | (UInt32(byte(data, 28)) << 8) | (UInt32(byte(data, 29)) << 16))
                depth = 32
            }
            return CoverImageInfo(mime: "image/webp", width: width, height: height, depth: depth)
        }

        return nil
    }

    static func readBE16(_ data: Data, offset: Int) -> UInt16 {
        let base = data.startIndex + offset
        return (UInt16(data[base]) << 8) | UInt16(data[base + 1])
    }

    static func readBE32(_ data: Data, offset: Int) -> UInt32 {
        let base = data.startIndex + offset
        return (UInt32(data[base]) << 24) |
            (UInt32(data[base + 1]) << 16) |
            (UInt32(data[base + 2]) << 8) |
            UInt32(data[base + 3])
    }

    static func byte(_ data: Data, _ offset: Int) -> UInt8 {
        data[data.startIndex + offset]
    }

    static func hasASCII(_ data: Data, offset: Int, _ text: String) -> Bool {
        let bytes = Array(text.utf8)
        guard offset >= 0, data.count >= offset + bytes.count else {
            return false
        }
        let base = data.startIndex + offset
        for (index, value) in bytes.enumerated() {
            if data[base + index] != value {
                return false
            }
        }
        return true
    }
}
