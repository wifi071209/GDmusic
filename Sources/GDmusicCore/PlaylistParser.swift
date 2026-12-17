import Foundation

public enum PlaylistParser {
    public static func parseNeteasePlaylistID(from input: String) -> String? {
        let trimmed = input.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            return nil
        }

        let bytes = Array(trimmed.utf8)
        if isASCIIDigits(bytes) {
            return String(decoding: bytes, as: UTF8.self)
        }

        if let value = digitsAfter(
            pattern: Array("id=".utf8),
            in: bytes,
            requiresBoundary: true
        ) {
            return value
        }

        if let value = digitsAfter(
            pattern: Array("/playlist/".utf8),
            in: bytes,
            requiresBoundary: false
        ) {
            return value
        }

        return nil
    }

    private static func digitsAfter(
        pattern: [UInt8],
        in bytes: [UInt8],
        requiresBoundary: Bool
    ) -> String? {
        guard !pattern.isEmpty, bytes.count >= pattern.count else {
            return nil
        }

        var index = 0
        while index + pattern.count <= bytes.count {
            var matched = true
            for offset in 0..<pattern.count {
                if bytes[index + offset] != pattern[offset] {
                    matched = false
                    break
                }
            }

            if matched {
                let boundaryOK: Bool
                if requiresBoundary && index > 0 {
                    let previous = bytes[index - 1]
                    boundaryOK = previous == 0x3F || previous == 0x26 || previous == 0x23 || previous == 0x2F
                } else {
                    boundaryOK = true
                }

                if boundaryOK {
                    let start = index + pattern.count
                    var finish = start
                    while finish < bytes.count && isASCIIDigit(bytes[finish]) {
                        finish += 1
                    }
                    if finish > start {
                        return String(decoding: bytes[start..<finish], as: UTF8.self)
                    }
                }
            }
            index += 1
        }
        return nil
    }

    private static func isASCIIDigits(_ bytes: [UInt8]) -> Bool {
        !bytes.isEmpty && bytes.allSatisfy(isASCIIDigit)
    }

    private static func isASCIIDigit(_ byte: UInt8) -> Bool {
        byte >= 0x30 && byte <= 0x39
    }
}
