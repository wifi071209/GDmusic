import Foundation

extension GDClient {
    public func importNeteasePlaylist(playlistID: String) async throws -> PlaylistResult {
        guard !playlistID.isEmpty && playlistID.utf8.allSatisfy({ $0 >= 0x30 && $0 <= 0x39 }) else {
            throw GDError(kind: .invalidInput, message: "歌单 ID 无效。")
        }

        let detailURL = try makeNeteaseURL(
            path: "/api/v6/playlist/detail",
            queryItems: [
                URLQueryItem(name: "id", value: playlistID),
                URLQueryItem(name: "n", value: "1000"),
                URLQueryItem(name: "s", value: "8")
            ]
        )
        let data = try await neteaseFetch(url: detailURL)

        let root: Any
        do {
            root = try JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed])
        } catch {
            throw GDError(kind: .playlist, message: "导入歌单失败：返回数据无法解析")
        }

        guard let rootObject = root as? [String: Any],
              let playlist = rootObject["playlist"] as? [String: Any] else {
            let apiMessage = SongJSONParser.apiError(from: root)
            throw GDError(
                kind: .playlist,
                message: apiMessage.isEmpty ? "歌单不存在或无法访问。" : "导入歌单失败：\(apiMessage)"
            )
        }

        let rawName = JSONSupport.string(playlist["name"])
        let playlistName = rawName.isEmpty ? "网易云歌单" : rawName
        let maxTracks = 3000
        let batchSize = 200

        var byID: [String: Song] = [:]
        var initialSongs: [Song] = []
        if let tracks = playlist["tracks"] as? [Any] {
            for case let track as [String: Any] in tracks {
                let song = SongJSONParser.parse(track: track, defaultSource: "netease")
                guard !song.songID.isEmpty, !song.name.isEmpty else {
                    continue
                }
                if byID[song.songID] == nil {
                    byID[song.songID] = song
                    initialSongs.append(song)
                }
            }
        }

        var order: [String] = []
        var seenOrder = Set<String>()
        if let trackIDs = playlist["trackIds"] as? [Any] {
            for item in trackIDs {
                if order.count >= maxTracks {
                    break
                }
                let id: String
                if let object = item as? [String: Any] {
                    id = JSONSupport.string(object["id"])
                } else {
                    id = JSONSupport.string(item)
                }
                if !id.isEmpty && seenOrder.insert(id).inserted {
                    order.append(id)
                }
            }
        }
        if order.isEmpty {
            for song in initialSongs {
                if order.count >= maxTracks {
                    break
                }
                order.append(song.songID)
            }
        }

        var missing: [String] = []
        for id in order where byID[id] == nil {
            missing.append(id)
        }

        var start = 0
        while start < missing.count {
            if Task.isCancelled {
                throw GDError.cancelled
            }
            let end = min(start + batchSize, missing.count)
            let idList = "[" + missing[start..<end].joined(separator: ",") + "]"
            let songDetailURL = try makeNeteaseURL(
                path: "/api/song/detail",
                queryItems: [URLQueryItem(name: "ids", value: idList)]
            )
            do {
                let detailData = try await neteaseFetch(url: songDetailURL)
                let detailRoot = try JSONSerialization.jsonObject(with: detailData, options: [.fragmentsAllowed])
                if let detailObject = detailRoot as? [String: Any],
                   let songs = detailObject["songs"] as? [Any] {
                    for case let track as [String: Any] in songs {
                        let song = SongJSONParser.parse(track: track, defaultSource: "netease")
                        if !song.songID.isEmpty && !song.name.isEmpty {
                            byID[song.songID] = song
                        }
                    }
                }
            } catch let error as GDError {
                if error.kind == .cancelled {
                    throw error
                }
            } catch {
                // Batch detail failures are tolerated; available metadata is kept.
            }
            start = end
        }

        let songs = order.compactMap { byID[$0] }
        guard !songs.isEmpty else {
            throw GDError(kind: .playlist, message: "歌单为空或无法读取歌曲信息。")
        }

        let reportedCount = JSONSupport.integer(playlist["trackCount"]) ?? songs.count
        let totalCount = reportedCount > 0 ? reportedCount : songs.count
        return PlaylistResult(
            name: playlistName,
            songs: songs,
            totalCount: totalCount,
            truncated: songs.count < totalCount
        )
    }

    func makeNeteaseURL(path: String, queryItems: [URLQueryItem]) throws -> URL {
        var components = URLComponents()
        components.scheme = "https"
        components.host = "music.163.com"
        components.path = path
        components.queryItems = queryItems
        guard let url = components.url else {
            throw GDError(kind: .playlist, message: "无法生成网易云歌单接口地址")
        }
        return url
    }

    func neteaseFetch(url: URL) async throws -> Data {
        let headers = [
            "Accept": "application/json",
            "Referer": "https://music.163.com/",
            "User-Agent": "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36"
        ]
        let response = try await transport.fetch(makeRequest(url: url, headers: headers))
        guard (200..<300).contains(response.statusCode) else {
            let apiMessage = extractAPIError(from: response.data)
            var message = "服务器返回 HTTP \(response.statusCode)"
            if !apiMessage.isEmpty {
                message += "：\(apiMessage)"
            }
            throw GDError(
                kind: .http,
                message: message,
                statusCode: response.statusCode,
                retryAfterSeconds: response.retryAfterSeconds
            )
        }
        return response.data
    }
}
