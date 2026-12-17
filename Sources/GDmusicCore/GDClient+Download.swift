import Foundation

struct CoverDownload {
    let data: Data
    let mime: String
}

extension GDClient {
    public func downloadSong(
        song: Song,
        bitrate: Int,
        saveDirectory: URL,
        callbacks: DownloadCallbacks = DownloadCallbacks()
    ) async throws -> DownloadResult {
        if Task.isCancelled {
            throw GDError.cancelled
        }

        let initialLink = try await getSongURL(songID: song.songID, bitrate: bitrate, source: song.source)
        callbacks.onLinkReady?(initialLink)

        var result = DownloadResult()
        let expected = AudioFormatDetector.detectFromURL(initialLink.url, bitrate: bitrate)
        result.sourceExt = expected.ext
        result.ext = expected.ext
        result.isLossless = expected.isLossless
        result.losslessFallback = bitrate >= 740 && !expected.isLossless
        callbacks.onFormatReady?(result)

        let cleanDirectory = saveDirectory.standardizedFileURL
        do {
            try FileManager.default.createDirectory(
                at: cleanDirectory,
                withIntermediateDirectories: true,
                attributes: nil
            )
        } catch {
            throw GDError(kind: .file, message: "无法创建保存目录：\(cleanDirectory.path)")
        }

        let partURL = FileManager.default.temporaryDirectory
            .appendingPathComponent("gdmusic_\(UUID().uuidString).part")
        defer {
            try? FileManager.default.removeItem(at: partURL)
        }

        let finalLink = try await downloadAudioToPartFile(
            songID: song.songID,
            source: song.source,
            bitrate: bitrate,
            initialLink: initialLink,
            partURL: partURL,
            onProgress: callbacks.onProgress
        )

        let musicData: Data
        do {
            musicData = try Data(contentsOf: partURL)
        } catch {
            throw GDError(kind: .file, message: "读取下载临时文件失败")
        }
        guard !musicData.isEmpty else {
            throw GDError(kind: .network, message: "下载内容为空")
        }

        let body = AudioFormatDetector.stripExistingID3(musicData)
        let detectedByData = AudioFormatDetector.detectFromData(body)
        let recognizedByData = detectedByData != nil
        let sourceFormat = detectedByData ?? AudioFormatDetector.detectFromURL(finalLink.url, bitrate: bitrate)

        result.sourceExt = sourceFormat.ext
        result.ext = sourceFormat.ext
        result.isLossless = sourceFormat.isLossless
        result.losslessFallback = bitrate >= 740 && !sourceFormat.isLossless
        result.transcoded = false

        var finalBody = body
        if !recognizedByData || (sourceFormat.ext != ".mp3" && sourceFormat.ext != ".flac") {
            do {
                finalBody = try FLACTranscoder.transcode(data: body, sourceExt: sourceFormat.ext)
                result.ext = ".flac"
                result.transcoded = true
            } catch let error as GDError where error.kind == .cancelled {
                throw error
            } catch {
                let directlyPlayable = recognizedByData && sourceFormat.isPlayable && sourceFormat.ext != ".ape"
                if !directlyPlayable {
                    throw GDError(
                        kind: .format,
                        message: "音频格式无法转换为可直接播放的格式：\(error.localizedDescription)"
                    )
                }
                result.formatWarning = "音频转换失败，已保留原始可播放格式：\(error.localizedDescription)"
                result.ext = sourceFormat.ext
            }
        }

        let album = song.album.isEmpty ? "下载的歌曲" : song.album
        var coverData = Data()
        var coverMime = ""
        let canTag = result.ext == ".flac" || result.ext == ".mp3"
        result.coverAttempted = canTag && !song.album.isEmpty &&
            (!song.coverURL.isEmpty || !song.coverID.isEmpty)
        if result.coverAttempted {
            do {
                let cover = try await fetchCoverForSong(song)
                coverData = cover.data
                coverMime = cover.mime
            } catch let error as GDError where error.kind == .cancelled {
                throw error
            } catch {
                result.coverError = error.localizedDescription
            }
        }

        var finalData: Data
        if result.ext == ".flac" {
            if let tagged = AudioTagging.buildFLACWithTags(
                flac: finalBody,
                title: song.name,
                artist: song.artist,
                album: album,
                coverData: coverData
            ) {
                finalData = tagged.data
                result.coverEmbedded = tagged.embedded
                if !coverData.isEmpty && !tagged.embedded && result.coverError.isEmpty {
                    result.coverError = "封面格式不支持"
                }
            } else {
                finalData = finalBody
                result.coverEmbedded = false
                result.coverError = "FLAC 标签写入失败"
            }
        } else if result.ext == ".mp3" {
            let tag = AudioTagging.buildID3v23(
                title: song.name,
                artist: song.artist,
                album: album,
                coverData: coverData,
                coverMime: coverMime
            )
            var combined = Data(capacity: tag.count + finalBody.count)
            combined.append(tag)
            combined.append(finalBody)
            finalData = combined
            result.coverEmbedded = !coverData.isEmpty && !coverMime.isEmpty
        } else {
            finalData = finalBody
            result.coverEmbedded = false
        }

        let safeName = FilenameSanitizer.safeFilename("\(song.artist) - \(song.name)")
        let fileURL = cleanDirectory.appendingPathComponent(safeName + result.ext)
        do {
            try finalData.write(to: fileURL, options: .atomic)
        } catch {
            throw GDError(kind: .file, message: "保存文件失败：\(fileURL.path)")
        }

        result.ok = true
        result.filePath = fileURL.path
        result.url = finalLink.url
        result.fileSize = finalLink.size
        result.actualBitrate = finalLink.bitrate
        result.bytesWritten = Int64(finalData.count)
        return result
    }

    func downloadAudioToPartFile(
        songID: String,
        source: String,
        bitrate: Int,
        initialLink: SongURL,
        partURL: URL,
        onProgress: (@Sendable (Int64, Int64?, Bool) -> Bool)?
    ) async throws -> SongURL {
        var currentLink = initialLink
        var lastError = GDError(kind: .network, message: "下载失败")

        for attempt in 0..<4 {
            if Task.isCancelled {
                throw GDError.cancelled
            }
            guard let url = URL(string: currentLink.url) else {
                throw GDError(kind: .network, message: "下载地址无效")
            }

            let existing = existingFileSize(at: partURL)
            var request = URLRequest(
                url: url,
                cachePolicy: .reloadIgnoringLocalCacheData,
                timeoutInterval: 30
            )
            request.setValue("GDmusic-Mac/1.1", forHTTPHeaderField: "User-Agent")
            if existing > 0 {
                request.setValue("bytes=\(existing)-", forHTTPHeaderField: "Range")
            }

            do {
                _ = try await transport.download(
                    request: request,
                    destination: partURL,
                    existingSize: existing,
                    onProgress: onProgress
                )
                return currentLink
            } catch let error as GDError {
                if error.kind == .cancelled {
                    throw error
                }
                lastError = error
                let status = error.statusCode
                if status == 416 {
                    try? FileManager.default.removeItem(at: partURL)
                }
                let retryableStatus = status == 403 || status == 404 || status == 408 ||
                    status == 416 || status == 429 || (status ?? 0) >= 500
                let retryable = error.kind == .network ||
                    (error.kind == .http && retryableStatus)
                if !retryable || attempt == 3 {
                    throw error
                }

                invalidateSongURLCache(songID: songID, bitrate: bitrate, source: source)
                do {
                    currentLink = try await getSongURL(
                        songID: songID,
                        bitrate: bitrate,
                        source: source
                    )
                } catch let refreshError as GDError {
                    if refreshError.kind == .cancelled {
                        throw refreshError
                    }
                    lastError = refreshError
                } catch {
                    lastError = GDError(kind: .network, message: error.localizedDescription)
                }

                try await sleepBackoff(attempt: attempt, retryAfterSeconds: error.retryAfterSeconds)
            } catch {
                if Task.isCancelled || HTTPTransport.isCancellation(error) {
                    throw GDError.cancelled
                }
                throw GDError(kind: .network, message: "下载失败：\(error.localizedDescription)")
            }
        }

        throw lastError
    }

    func existingFileSize(at url: URL) -> Int64 {
        guard let attributes = try? FileManager.default.attributesOfItem(atPath: url.path),
              let size = attributes[.size] as? NSNumber else {
            return 0
        }
        return size.int64Value
    }

    func fetchCoverForSong(_ song: Song) async throws -> CoverDownload {
        guard !song.album.isEmpty else {
            throw GDError(kind: .api, message: "未找到专辑封面")
        }

        var lastError: GDError?
        if SongJSONParser.isHTTPURL(song.coverURL) {
            do {
                return try await tryDownloadCover(song.coverURL)
            } catch let error as GDError {
                if error.kind == .cancelled {
                    throw error
                }
                lastError = error
            } catch {
                lastError = GDError(kind: .api, message: "封面下载失败：\(error.localizedDescription)")
            }
        }

        if !song.coverID.isEmpty {
            do {
                let resolved = try await getCoverURL(coverID: song.coverID, source: song.source)
                if !resolved.isEmpty && resolved != song.coverURL {
                    return try await tryDownloadCover(resolved)
                }
                if lastError == nil {
                    lastError = GDError(kind: .api, message: "未能解析封面地址")
                }
            } catch let error as GDError {
                if error.kind == .cancelled {
                    throw error
                }
                if lastError == nil {
                    lastError = error
                }
            } catch {
                if lastError == nil {
                    lastError = GDError(kind: .api, message: error.localizedDescription)
                }
            }
        }

        throw lastError ?? GDError(kind: .api, message: "未找到专辑封面")
    }

    func tryDownloadCover(_ urlString: String) async throws -> CoverDownload {
        let maxCoverBytes: Int64 = 8 * 1024 * 1024
        guard SongJSONParser.isHTTPURL(urlString), let url = URL(string: urlString) else {
            throw GDError(kind: .api, message: "封面地址无效")
        }

        let response = try await transport.fetch(makeRequest(url: url, acceptJSON: false))
        guard (200..<300).contains(response.statusCode) else {
            throw GDError(
                kind: .http,
                message: "封面下载失败：服务器返回 HTTP \(response.statusCode)",
                statusCode: response.statusCode,
                retryAfterSeconds: response.retryAfterSeconds
            )
        }
        if let contentLength = response.contentLength, contentLength > maxCoverBytes {
            throw GDError(kind: .api, message: "封面文件过大")
        }
        guard !response.data.isEmpty else {
            throw GDError(kind: .api, message: "封面下载失败")
        }
        if Int64(response.data.count) > maxCoverBytes {
            throw GDError(kind: .api, message: "封面文件过大")
        }
        guard let info = AudioFormatDetector.detectCoverImage(response.data) else {
            throw GDError(kind: .api, message: "封面格式不支持")
        }
        return CoverDownload(data: response.data, mime: info.mime)
    }
}
