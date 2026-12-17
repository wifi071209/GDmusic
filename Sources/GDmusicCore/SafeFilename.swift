import Foundation

public enum FilenameSanitizer {
    public static func safeFilename(_ name: String, maxUTF8Bytes: Int = 180) -> String {
        var result = ""
        for scalar in name.unicodeScalars {
            if scalar.value >= 0x80 {
                result.append(contentsOf: String(scalar))
                continue
            }

            let value = scalar.value
            let isDigit = value >= 0x30 && value <= 0x39
            let isUpper = value >= 0x41 && value <= 0x5A
            let isLower = value >= 0x61 && value <= 0x7A
            let isAllowed = value == 0x20 || value == 0x2E || value == 0x2D ||
                value == 0x5F || value == 0x26 || value == 0x28 || value == 0x29
            if isDigit || isUpper || isLower || isAllowed {
                result.append(contentsOf: String(scalar))
            }
        }

        result = result.trimmingCharacters(in: .whitespacesAndNewlines)
        while let last = result.last, last == "." || last == " " {
            result.removeLast()
        }

        if result.utf8.count > maxUTF8Bytes {
            var limited = ""
            var used = 0
            for character in result {
                let text = String(character)
                let bytes = text.utf8.count
                if used + bytes > maxUTF8Bytes {
                    break
                }
                limited.append(character)
                used += bytes
            }
            result = limited
        }

        while let last = result.last, last == "." || last == " " {
            result.removeLast()
        }
        return result.isEmpty ? "song" : result
    }
}
