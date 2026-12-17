import Foundation

actor GDRateLimiter {
    private var timestamps: [Date] = []

    func reserveSlot(now: Date) -> TimeInterval {
        timestamps.removeAll { now.timeIntervalSince($0) >= 61.0 }

        var wait: TimeInterval = 0
        let shortWindow = timestamps.filter { now.timeIntervalSince($0) < 11.0 }
        if shortWindow.count >= 5, let oldest = shortWindow.first {
            wait = max(wait, 11.0 - now.timeIntervalSince(oldest) + 0.25)
        }
        if timestamps.count >= 10, let oldest = timestamps.first {
            wait = max(wait, 61.0 - now.timeIntervalSince(oldest) + 0.25)
        }

        if wait <= 0 {
            timestamps.append(now)
            return 0
        }
        return wait
    }
}

struct CachedSongURL: Sendable {
    let url: String
    let size: String
    let bitrate: String
    let expiresAt: Date
}

public actor GDClient {
    public static let shared = GDClient()

    let transport: HTTPTransport
    let rateLimiter: GDRateLimiter
    var songURLCache: [String: CachedSongURL] = [:]

    init(transport: HTTPTransport = .shared) {
        self.transport = transport
        self.rateLimiter = GDRateLimiter()
    }

    func waitForRateSlot() async throws {
        while true {
            if Task.isCancelled {
                throw GDError.cancelled
            }
            let wait = await rateLimiter.reserveSlot(now: Date())
            if wait <= 0 {
                return
            }
            let clamped = min(max(wait, 0.05), 1.0)
            let nanoseconds = UInt64(clamped * 1_000_000_000)
            do {
                try await Task.sleep(nanoseconds: nanoseconds)
            } catch {
                throw GDError.cancelled
            }
        }
    }

    func makeGDURL(queryItems: [URLQueryItem]) throws -> URL {
        var components = URLComponents()
        components.scheme = "https"
        components.host = "music-api.gdstudio.xyz"
        components.path = "/api.php"
        components.queryItems = queryItems
        guard let url = components.url else {
            throw GDError(kind: .api, message: "无法生成接口地址")
        }
        return url
    }

    func makeRequest(
        url: URL,
        headers: [String: String] = [:],
        acceptJSON: Bool = true
    ) -> URLRequest {
        var request = URLRequest(
            url: url,
            cachePolicy: .reloadIgnoringLocalCacheData,
            timeoutInterval: 30
        )
        request.setValue("GDmusic-Mac/1.1", forHTTPHeaderField: "User-Agent")
        if acceptJSON {
            request.setValue("application/json", forHTTPHeaderField: "Accept")
        }
        for (key, value) in headers {
            request.setValue(value, forHTTPHeaderField: key)
        }
        return request
    }

    func computeBackoff(attempt: Int, retryAfterSeconds: Int?) -> TimeInterval {
        let shift = min(max(attempt, 0), 5)
        var delay = Double(1 << shift) + Double.random(in: 0...1)
        if let retryAfterSeconds, retryAfterSeconds > 0 {
            delay = max(delay, Double(min(retryAfterSeconds, 120)))
        }
        return min(delay, 120)
    }

    func sleepBackoff(attempt: Int, retryAfterSeconds: Int?) async throws {
        let seconds = computeBackoff(attempt: attempt, retryAfterSeconds: retryAfterSeconds)
        let nanoseconds = UInt64(seconds * 1_000_000_000)
        do {
            try await Task.sleep(nanoseconds: nanoseconds)
        } catch {
            throw GDError.cancelled
        }
    }

    func gdAPIGet(url: URL) async throws -> Data {
        var lastError: GDError?

        for attempt in 0..<4 {
            if Task.isCancelled {
                throw GDError.cancelled
            }
            try await waitForRateSlot()

            do {
                let response = try await transport.fetch(makeRequest(url: url))
                if (200..<300).contains(response.statusCode) {
                    return response.data
                }

                let apiMessage = extractAPIError(from: response.data)
                var message = "服务器返回 HTTP \(response.statusCode)"
                if !apiMessage.isEmpty {
                    message += "：\(apiMessage)"
                }
                let error = GDError(
                    kind: .http,
                    message: message,
                    statusCode: response.statusCode,
                    retryAfterSeconds: response.retryAfterSeconds
                )
                let retryable = response.statusCode == 429 ||
                    response.statusCode == 502 ||
                    response.statusCode == 503 ||
                    response.statusCode == 504
                if !retryable || attempt == 3 {
                    throw error
                }
                lastError = error
                try await sleepBackoff(attempt: attempt, retryAfterSeconds: response.retryAfterSeconds)
            } catch let error as GDError {
                if error.kind == .cancelled {
                    throw error
                }
                if error.kind == .network && attempt < 3 {
                    lastError = error
                    try await sleepBackoff(attempt: attempt, retryAfterSeconds: nil)
                    continue
                }
                throw error
            }
        }

        throw lastError ?? GDError(kind: .network, message: "请求失败")
    }

    func extractAPIError(from data: Data) -> String {
        guard let root = try? JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed]) else {
            return ""
        }
        return SongJSONParser.apiError(from: root)
    }

    public func searchSongs(keyword: String, source: String = "") async throws -> [Song] {
        let trimmed = keyword.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            throw GDError(kind: .invalidInput, message: "请输入歌曲关键词")
        }
        let sourceID = source.isEmpty ? GDmusicCatalog.defaultSourceID : source
        let url = try makeGDURL(queryItems: [
            URLQueryItem(name: "types", value: "search"),
            URLQueryItem(name: "source", value: sourceID),
            URLQueryItem(name: "name", value: trimmed),
            URLQueryItem(name: "count", value: "15"),
            URLQueryItem(name: "pages", value: "1")
        ])

        let data = try await gdAPIGet(url: url)
        let root: Any
        do {
            root = try JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed])
        } catch {
            throw GDError(kind: .api, message: "接口返回数据无法解析：\(error.localizedDescription)")
        }

        if let items = root as? [Any] {
            var songs: [Song] = []
            for item in items.prefix(10) {
                guard let object = item as? [String: Any] else {
                    continue
                }
                let song = SongJSONParser.parse(track: object, defaultSource: sourceID)
                if !song.songID.isEmpty && !song.name.isEmpty {
                    songs.append(song)
                }
            }
            if songs.isEmpty {
                throw GDError(kind: .notFound, message: "未找到相关歌曲")
            }
            return songs
        }

        let apiMessage = SongJSONParser.apiError(from: root)
        if !apiMessage.isEmpty {
            throw GDError(kind: .api, message: "接口返回错误：\(apiMessage)")
        }
        throw GDError(kind: .notFound, message: "未找到相关歌曲")
    }

    public func getSongURL(
        songID: String,
        bitrate: Int,
        source: String = ""
    ) async throws -> SongURL {
        let sourceID = source.isEmpty ? GDmusicCatalog.defaultSourceID : source
        let cacheKey = "\(sourceID)|\(songID)|\(bitrate)"

        if let cached = songURLCache[cacheKey], cached.expiresAt > Date() {
            return SongURL(url: cached.url, size: cached.size, bitrate: cached.bitrate)
        }
        songURLCache.removeValue(forKey: cacheKey)

        let url = try makeGDURL(queryItems: [
            URLQueryItem(name: "types", value: "url"),
            URLQueryItem(name: "source", value: sourceID),
            URLQueryItem(name: "id", value: songID),
            URLQueryItem(name: "br", value: String(bitrate))
        ])
        let data = try await gdAPIGet(url: url)
        let root: Any
        do {
            root = try JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed])
        } catch {
            throw GDError(kind: .api, message: "获取歌曲链接失败：返回数据无法解析")
        }

        guard let object = root as? [String: Any] else {
            let apiMessage = SongJSONParser.apiError(from: root)
            if !apiMessage.isEmpty {
                throw GDError(kind: .api, message: "获取歌曲链接失败：\(apiMessage)")
            }
            throw GDError(kind: .api, message: "获取歌曲链接失败：接口未返回歌曲链接")
        }

        let songURL = JSONSupport.string(object["url"])
        let size = JSONSupport.string(object["size"])
        let actualBitrate = JSONSupport.string(object["br"])
        guard !songURL.isEmpty else {
            let apiMessage = SongJSONParser.apiError(from: root)
            if !apiMessage.isEmpty {
                throw GDError(kind: .api, message: "获取歌曲链接失败：\(apiMessage)")
            }
            throw GDError(kind: .api, message: "获取歌曲链接失败：接口未返回歌曲链接")
        }

        if songURLCache.count > 512 {
            songURLCache.removeAll(keepingCapacity: false)
        }
        songURLCache[cacheKey] = CachedSongURL(
            url: songURL,
            size: size,
            bitrate: actualBitrate,
            expiresAt: Date().addingTimeInterval(300)
        )
        return SongURL(url: songURL, size: size, bitrate: actualBitrate)
    }

    func invalidateSongURLCache(songID: String, bitrate: Int, source: String) {
        let sourceID = source.isEmpty ? GDmusicCatalog.defaultSourceID : source
        let cacheKey = "\(sourceID)|\(songID)|\(bitrate)"
        songURLCache.removeValue(forKey: cacheKey)
    }

    public func getCoverURL(coverID: String, source: String = "") async throws -> String {
        guard !coverID.isEmpty else {
            throw GDError(kind: .api, message: "缺少专辑封面 ID")
        }
        let sourceID = source.isEmpty ? GDmusicCatalog.defaultSourceID : source
        var lastError = "封面接口未返回可用地址"

        for size in [500, 300] {
            if Task.isCancelled {
                throw GDError.cancelled
            }
            let url: URL
            do {
                url = try makeGDURL(queryItems: [
                    URLQueryItem(name: "types", value: "pic"),
                    URLQueryItem(name: "source", value: sourceID),
                    URLQueryItem(name: "id", value: coverID),
                    URLQueryItem(name: "size", value: String(size))
                ])
            } catch {
                throw error
            }

            do {
                let data = try await gdAPIGet(url: url)
                let root = try JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed])
                if let resolved = coverURLFromResponse(root) {
                    return resolved
                }
                let apiMessage = SongJSONParser.apiError(from: root)
                if !apiMessage.isEmpty {
                    lastError = apiMessage
                }
            } catch let error as GDError {
                if error.kind == .cancelled {
                    throw error
                }
                lastError = error.localizedDescription
            } catch {
                lastError = error.localizedDescription
            }
        }

        throw GDError(kind: .api, message: lastError)
    }

    private func coverURLFromResponse(_ root: Any) -> String? {
        if let text = root as? String {
            return SongJSONParser.isHTTPURL(text) ? SongJSONParser.normalizeCoverURL(text) : nil
        }
        guard let object = root as? [String: Any] else {
            return nil
        }
        let direct = JSONSupport.string(object["url"])
        if SongJSONParser.isHTTPURL(direct) {
            return SongJSONParser.normalizeCoverURL(direct)
        }
        if let data = object["data"] as? [String: Any] {
            let nested = JSONSupport.string(data["url"])
            if SongJSONParser.isHTTPURL(nested) {
                return SongJSONParser.normalizeCoverURL(nested)
            }
        }
        return nil
    }
}
