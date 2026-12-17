import Foundation

enum JSONSupport {
    static func object(_ value: Any?) -> [String: Any]? {
        value as? [String: Any]
    }

    static func array(_ value: Any?) -> [Any]? {
        value as? [Any]
    }

    static func string(_ value: Any?) -> String {
        if let text = value as? String {
            return text
        }
        if let number = value as? NSNumber {
            return number.stringValue
        }
        if let value = value as? Int {
            return String(value)
        }
        if let value = value as? Double {
            return String(value)
        }
        return ""
    }

    static func integer(_ value: Any?) -> Int? {
        if let number = value as? NSNumber {
            return number.intValue
        }
        if let text = value as? String {
            return Int(text.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        return nil
    }
}

enum SongJSONParser {
    static func parse(track: [String: Any], defaultSource: String) -> Song {
        let rawSource = JSONSupport.string(track["source"])
        let source = rawSource.isEmpty ? defaultSource : rawSource

        let rawID = JSONSupport.string(track["id"])
        let songID = rawID.isEmpty ? JSONSupport.string(track["url_id"]) : rawID
        let name = JSONSupport.string(track["name"])

        let rawArtist = track["artist"] ?? track["ar"] ?? track["artists"]
        let artist = formatArtist(rawArtist)

        let rawAlbum = track["al"] ?? track["album"]
        let album = extractAlbumName(rawAlbum)

        var coverURL = extractCoverURL(from: rawAlbum)
        if coverURL.isEmpty {
            coverURL = extractCoverURL(from: track)
        }

        var coverID = extractCoverID(from: track)
        if coverID.isEmpty {
            coverID = extractCoverID(from: rawAlbum)
        }

        return Song(
            songID: songID,
            source: source,
            coverID: coverID,
            coverURL: coverURL,
            name: name,
            artist: artist,
            album: album
        )
    }

    static func apiError(from root: Any) -> String {
        guard let object = root as? [String: Any] else {
            return ""
        }
        for key in ["error", "msg", "message"] {
            let value = JSONSupport.string(object[key])
            if !value.isEmpty {
                return value
            }
        }
        return ""
    }

    static func isHTTPURL(_ value: String) -> Bool {
        let lower = value.lowercased()
        return lower.hasPrefix("http://") || lower.hasPrefix("https://")
    }

    private static func formatArtist(_ value: Any?) -> String {
        guard let value else {
            return ""
        }
        if let items = JSONSupport.array(value) {
            var names: [String] = []
            for item in items {
                let name = stringValue(item)
                if !name.isEmpty {
                    names.append(name)
                }
            }
            return names.joined(separator: " & ")
        }
        return stringValue(value)
    }

    private static func stringValue(_ value: Any?) -> String {
        if let object = JSONSupport.object(value) {
            return JSONSupport.string(object["name"])
        }
        return JSONSupport.string(value)
    }

    private static func extractAlbumName(_ value: Any?) -> String {
        guard let value else {
            return ""
        }
        if let object = JSONSupport.object(value) {
            return JSONSupport.string(object["name"])
        }
        return JSONSupport.string(value)
    }

    private static func extractCoverURL(from value: Any?) -> String {
        guard let object = JSONSupport.object(value) else {
            return ""
        }
        let keys = ["picUrl", "pic_url", "coverUrl", "cover_url", "pic", "cover"]
        for key in keys {
            let url = JSONSupport.string(object[key])
            if isHTTPURL(url) {
                return normalizeCoverURL(url)
            }
        }
        return ""
    }

    private static func extractCoverID(from value: Any?) -> String {
        guard let value else {
            return ""
        }
        if let object = JSONSupport.object(value) {
            let keys = ["pic_id", "cover_id", "picId", "pic_str", "pic", "cover"]
            for key in keys {
                let text = JSONSupport.string(object[key])
                if !text.isEmpty && !isHTTPURL(text) {
                    return text
                }
            }
            return ""
        }
        let text = JSONSupport.string(value)
        return text.isEmpty || isHTTPURL(text) ? "" : text
    }

    static func normalizeCoverURL(_ url: String) -> String {
        if url.lowercased().hasPrefix("http://") && url.contains("music.126.net") {
            return "https://" + String(url.dropFirst("http://".count))
        }
        return url
    }
}
