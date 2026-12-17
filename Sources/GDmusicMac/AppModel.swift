import Foundation
import Combine
import AppKit
import GDmusicCore

private final class ProgressThrottle: @unchecked Sendable {
    private let lock = NSLock()
    private var lastPost = Date.distantPast
    private var lastBucket = -1

    func shouldPost(received: Int64, total: Int64?) -> Bool {
        let now = Date()
        lock.lock()
        defer { lock.unlock() }

        if let total, total > 0 {
            let ratio = min(1.0, max(0.0, Double(received) / Double(total)))
            let bucket = Int(ratio * 1000.0)
            if lastBucket < 0 ||
                bucket >= lastBucket + 4 ||
                bucket >= 1000 ||
                now.timeIntervalSince(lastPost) >= 0.15 {
                lastBucket = bucket
                lastPost = now
                return true
            }
            return false
        }

        if now.timeIntervalSince(lastPost) >= 0.12 {
            lastPost = now
            return true
        }
        return false
    }
}

@MainActor
final class AppModel: ObservableObject {
    enum ProgressState: Equatable {
        case idle
        case indeterminate
        case determinate(Double)
    }

    @Published var keyword = ""
    @Published var playlistInput = ""
    @Published private(set) var songs: [Song] = []
    @Published var selectedSongIDs: Set<String> = []
    @Published var qualityIndex = 2
    @Published private(set) var sourceIndex = 0
    @Published private(set) var sourceStates: [SourceAvailabilityState]
    @Published private(set) var sourceNotes: [String]
    @Published private(set) var failedSongs: [Song] = []
    @Published private(set) var isBusy = false
    @Published private(set) var progress: ProgressState = .idle
    @Published private(set) var statusText = "就绪"
    @Published private(set) var logText = ""
    @Published var showAlert = false
    @Published var alertMessage = ""

    private let client = GDClient.shared
    private var activeTask: Task<Void, Never>?
    private var activeSearchSourceIndex = 0
    private var activeBatchID = UUID()

    init() {
        let sources = GDmusicCatalog.sources
        sourceStates = sources.map { $0.initiallyAvailable ? .available : .unavailable }
        sourceNotes = Array(repeating: "", count: sources.count)
        if let index = sources.firstIndex(where: { $0.id == GDmusicCatalog.defaultSourceID }) {
            sourceIndex = index
        }
    }

    var sourceStatusText: String {
        guard sourceStates.indices.contains(sourceIndex) else {
            return "状态：未验证"
        }
        var text = "状态：" + sourceStates[sourceIndex].baseText
        if sourceNotes.indices.contains(sourceIndex), !sourceNotes[sourceIndex].isEmpty {
            text += "（\(sourceNotes[sourceIndex])）"
        }
        return text
    }

    var selectedQuality: QualityOption {
        let index = min(max(qualityIndex, 0), GDmusicCatalog.qualities.count - 1)
        return GDmusicCatalog.qualities[index]
    }

    var canDownloadSelected: Bool {
        !isBusy && !selectedSongIDs.isEmpty
    }

    var canDownloadAll: Bool {
        !isBusy && !songs.isEmpty
    }

    var canRetryFailed: Bool {
        !isBusy && !failedSongs.isEmpty
    }

    var musicDirectoryURL: URL {
        let fileManager = FileManager.default
        let base = fileManager.urls(for: .musicDirectory, in: .userDomainMask).first
            ?? fileManager.homeDirectoryForCurrentUser.appendingPathComponent("Music", isDirectory: true)
        return base.appendingPathComponent("GDmusic", isDirectory: true)
    }

    func rowNumber(for song: Song) -> String {
        guard let index = songs.firstIndex(where: { $0.id == song.id }) else {
            return ""
        }
        return String(index + 1)
    }

    private func appendLog(_ message: String) {
        if logText.isEmpty {
            logText = message
        } else {
            logText += "\n" + message
        }
    }

    private func presentError(_ message: String) {
        alertMessage = message
        showAlert = true
    }

    private func setSourceState(
        index: Int,
        state: SourceAvailabilityState,
        note: String
    ) {
        guard GDmusicCatalog.sources.indices.contains(index) else {
            return
        }
        var states = sourceStates
        var notes = sourceNotes
        states[index] = state
        notes[index] = note
        sourceStates = states
        sourceNotes = notes
    }

    func selectSource(_ index: Int) {
        guard !isBusy, GDmusicCatalog.sources.indices.contains(index) else {
            return
        }
        sourceIndex = index
        statusText = "当前音源: \(GDmusicCatalog.sources[index].label)"
    }

    private static func isCancellation(_ error: Error) -> Bool {
        if error is CancellationError {
            return true
        }
        if let gdError = error as? GDError {
            return gdError.kind == .cancelled
        }
        return false
    }

    private static func errorMessage(_ error: Error, fallback: String) -> String {
        let message = error.localizedDescription.trimmingCharacters(in: .whitespacesAndNewlines)
        return message.isEmpty ? fallback : message
    }

    func startSearch() {
        guard !isBusy else {
            return
        }

        let query = keyword.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !query.isEmpty else {
            appendLog("错误: 请输入歌曲关键词。")
            presentError("请输入歌曲关键词。")
            return
        }

        let sourceIdx = min(max(sourceIndex, 0), GDmusicCatalog.sources.count - 1)
        let source = GDmusicCatalog.sources[sourceIdx]
        activeSearchSourceIndex = sourceIdx
        songs = []
        selectedSongIDs = []
        failedSongs = []
        isBusy = true
        progress = .indeterminate
        statusText = "正在搜索（\(source.label)）..."
        appendLog("正在搜索 [\(source.label)]: \(query)")
        if !source.initiallyAvailable {
            appendLog("提示: 该音源在官方文档中标记为暂未开放，仍将尝试搜索。")
        }

        activeTask?.cancel()
        activeTask = Task { [weak self] in
            guard let self else {
                return
            }
            do {
                let found = try await self.client.searchSongs(keyword: query, source: source.id)
                guard !Task.isCancelled else {
                    return
                }
                self.completeSearchSuccess(found)
            } catch {
                if Self.isCancellation(error) {
                    return
                }
                self.completeSearchFailure(error)
            }
        }
    }

    private func completeSearchSuccess(_ results: [Song]) {
        isBusy = false
        progress = .idle
        songs = results
        selectedSongIDs = []
        setSourceState(index: activeSearchSourceIndex, state: .available, note: "上次搜索成功")

        let message = "搜索完成，共找到 \(results.count) 首歌曲。"
        statusText = message
        appendLog(message)
    }

    private func completeSearchFailure(_ error: Error) {
        isBusy = false
        progress = .idle
        songs = []
        selectedSongIDs = []

        let message = Self.errorMessage(error, fallback: "搜索失败")
        let sourceIdx = activeSearchSourceIndex
        var state: SourceAvailabilityState = .unknown
        if sourceStates.indices.contains(sourceIdx) {
            state = sourceStates[sourceIdx]
        }

        let busyError = message.contains("429") ||
            message.contains("503") ||
            message.contains("超时") ||
            message.contains("无法连接") ||
            message.contains("无法解析") ||
            message.contains("网络错误") ||
            message.contains("服务器繁忙")
        let rejected = message.contains("HTTP 4")
        let notFound = message.contains("未找到")

        if busyError {
            state = .busy
            setSourceState(index: sourceIdx, state: state, note: "上次请求失败，请稍后重试")
        } else if rejected {
            state = .unavailable
            setSourceState(index: sourceIdx, state: state, note: "上次请求被拒绝")
        } else if notFound {
            setSourceState(index: sourceIdx, state: state, note: "上次搜索未找到歌曲")
        } else {
            setSourceState(index: sourceIdx, state: state, note: "上次搜索失败")
        }

        statusText = "搜索失败"
        appendLog("搜索失败: \(message)")
        presentError(message)
    }

    func startPlaylistImport() {
        guard !isBusy else {
            return
        }

        let input = playlistInput.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !input.isEmpty else {
            appendLog("错误: 请输入网易云歌单链接或歌单 ID。")
            presentError("请输入网易云歌单链接或歌单 ID。")
            return
        }
        guard let playlistID = PlaylistParser.parseNeteasePlaylistID(from: input) else {
            appendLog("错误: 无法识别歌单 ID。")
            presentError("无法识别歌单 ID，请粘贴网易云歌单链接或数字 ID。")
            return
        }

        if let neteaseIndex = GDmusicCatalog.sources.firstIndex(where: { $0.id == "netease" }) {
            sourceIndex = neteaseIndex
            activeSearchSourceIndex = neteaseIndex
        }
        songs = []
        selectedSongIDs = []
        failedSongs = []
        isBusy = true
        progress = .indeterminate
        statusText = "正在导入网易云歌单..."
        appendLog("正在导入网易云歌单（固定使用网易云音乐源）: \(input)")

        activeTask?.cancel()
        activeTask = Task { [weak self] in
            guard let self else {
                return
            }
            do {
                let result = try await self.client.importNeteasePlaylist(playlistID: playlistID)
                guard !Task.isCancelled else {
                    return
                }
                self.completePlaylistSuccess(result)
            } catch {
                if Self.isCancellation(error) {
                    return
                }
                self.completePlaylistFailure(error)
            }
        }
    }

    private func completePlaylistSuccess(_ result: PlaylistResult) {
        isBusy = false
        progress = .idle
        songs = result.songs
        selectedSongIDs = []

        let playlistName = result.name.isEmpty ? "网易云歌单" : result.name
        let message = "已导入歌单: \(playlistName)，共 \(result.songs.count) 首歌曲。"
        statusText = message
        appendLog(message)

        if result.truncated && result.totalCount > result.songs.count {
            appendLog("提示: 歌单共 \(result.totalCount) 首，当前仅导入前 \(result.songs.count) 首。")
        }
    }

    private func completePlaylistFailure(_ error: Error) {
        isBusy = false
        progress = .idle
        songs = []
        selectedSongIDs = []

        let message = Self.errorMessage(error, fallback: "导入歌单失败")
        statusText = "导入歌单失败"
        appendLog("导入歌单失败: \(message)")
        presentError(message)
    }

    func cancelCurrentTask() {
        activeTask?.cancel()
        activeTask = nil
        if isBusy {
            isBusy = false
            progress = .idle
            statusText = "操作已取消"
        }
    }

    func openMusicFolder() {
        let directory = musicDirectoryURL
        do {
            try FileManager.default.createDirectory(
                at: directory,
                withIntermediateDirectories: true,
                attributes: nil
            )
        } catch {
            let message = "无法创建音乐文件夹: \(directory.path)"
            appendLog("错误: \(message)")
            presentError(message)
            return
        }
        _ = NSWorkspace.shared.open(directory)
    }

    func downloadSelected() {
        startDownload(downloadAll: false, retryMode: false)
    }

    func downloadAll() {
        startDownload(downloadAll: true, retryMode: false)
    }

    func retryFailedDownloads() {
        startDownload(downloadAll: false, retryMode: true)
    }

    private func startDownload(downloadAll: Bool, retryMode: Bool) {
        guard !isBusy else {
            return
        }

        let jobs: [Song]
        if retryMode {
            guard !failedSongs.isEmpty else {
                appendLog("没有需要重试的失败歌曲。")
                return
            }
            jobs = failedSongs
        } else if downloadAll {
            guard !songs.isEmpty else {
                appendLog("错误: 当前列表为空，无法批量下载。")
                presentError("当前列表为空，请先搜索或导入歌单。")
                return
            }
            jobs = songs
        } else {
            jobs = songs.filter { selectedSongIDs.contains($0.id) }
            guard !jobs.isEmpty else {
                appendLog("错误: 请在歌曲列表中选择一首或多首歌曲。")
                presentError("请先选择要下载的歌曲。")
                return
            }
        }

        guard let firstJob = jobs.first else {
            return
        }

        let quality = selectedQuality
        let saveDirectory = musicDirectoryURL
        let batchID = UUID()
        activeBatchID = batchID
        activeTask?.cancel()
        failedSongs = []
        isBusy = true
        progress = .indeterminate

        let firstSourceLabel = GDmusicCatalog.sources.first(where: { $0.id == firstJob.source })?.label ??
            firstJob.source
        if retryMode {
            statusText = "正在重试失败歌曲 (\(jobs.count) 首)..."
            appendLog("开始重试失败歌曲: 共 \(jobs.count) 首 (\(quality.label))")
        } else if jobs.count == 1 {
            statusText = "正在获取歌曲链接..."
            appendLog("开始下载 [\(firstSourceLabel)]: \(firstJob.name) - \(firstJob.artist) (\(quality.label))")
        } else {
            statusText = "正在准备批量下载 (\(jobs.count) 首)..."
            appendLog("开始批量下载 [\(firstSourceLabel)]: 共 \(jobs.count) 首 (\(quality.label))")
        }

        activeTask = Task { [weak self] in
            guard let self else {
                return
            }

            var failures: [Song] = []
            var successCount = 0
            var lastError: String?

            for (index, song) in jobs.enumerated() {
                if Task.isCancelled {
                    break
                }

                if jobs.count == 1 {
                    self.statusText = "正在获取歌曲链接..."
                } else {
                    self.statusText = "正在获取第 \(index + 1)/\(jobs.count) 首歌曲链接: \(song.name)"
                    self.progress = .determinate(Double(index) / Double(jobs.count))
                }

                let throttle = ProgressThrottle()
                let callbacks = DownloadCallbacks(
                    onProgress: { [weak self] received, total, totalKnown in
                        if Task.isCancelled {
                            return false
                        }
                        guard throttle.shouldPost(
                            received: received,
                            total: totalKnown ? total : nil
                        ) else {
                            return true
                        }

                        Task { @MainActor [weak self] in
                            guard let self,
                                  self.activeBatchID == batchID,
                                  self.isBusy else {
                                return
                            }

                            if totalKnown, let total, total > 0 {
                                let fraction = min(1.0, max(0.0, Double(received) / Double(total)))
                                let overall = (Double(index) + fraction) / Double(jobs.count)
                                self.progress = .determinate(overall)
                                let percent = Int(fraction * 100.0)
                                if jobs.count == 1 {
                                    self.statusText = "正在下载歌曲: \(song.name) (\(percent)%)"
                                } else {
                                    self.statusText = "正在下载 \(index + 1)/\(jobs.count): \(song.name) (\(percent)%)"
                                }
                            } else {
                                self.progress = .indeterminate
                                if jobs.count == 1 {
                                    self.statusText = "正在下载歌曲: \(song.name)"
                                } else {
                                    self.statusText = "正在下载第 \(index + 1)/\(jobs.count) 首: \(song.name)"
                                }
                            }
                        }
                        return true
                    }
                )

                do {
                    let result = try await self.client.downloadSong(
                        song: song,
                        bitrate: quality.bitrate,
                        saveDirectory: saveDirectory,
                        callbacks: callbacks
                    )
                    if Task.isCancelled {
                        break
                    }
                    successCount += 1
                    self.appendDownloadResultLog(
                        song: song,
                        result: result,
                        single: jobs.count == 1
                    )
                } catch {
                    if Self.isCancellation(error) {
                        break
                    }
                    let message = Self.errorMessage(error, fallback: "下载失败")
                    lastError = message
                    failures.append(song)
                    if jobs.count == 1 {
                        self.appendLog("下载失败: \(message)")
                    } else {
                        self.appendLog("下载失败 (\(song.name)): \(message)")
                    }
                }
            }

            if Task.isCancelled {
                self.finishCancelledDownload(batchID: batchID)
                return
            }

            self.finishDownload(
                batchID: batchID,
                jobs: jobs,
                successCount: successCount,
                failures: failures,
                lastError: lastError,
                retryMode: retryMode
            )
        }
    }

    private func appendDownloadResultLog(song: Song, result: DownloadResult, single: Bool) {
        guard result.ok else {
            return
        }

        if single {
            appendLog("下载完成，已保存到: \(result.filePath)")
        } else {
            appendLog("下载完成: \(song.name) - \(song.artist)")
            appendLog("已保存到: \(result.filePath)")
        }

        if result.bytesWritten > 0 {
            let megabytes = Double(result.bytesWritten) / 1024.0 / 1024.0
            appendLog(String(format: "文件大小: %.2f MB", megabytes))
        }
        if !result.actualBitrate.isEmpty {
            appendLog("实际码率: \(result.actualBitrate) kbps")
        }
        if result.losslessFallback {
            var fallback = "提示: 已请求无损音质，但接口未提供无损音源"
            if result.ext == ".mp3" {
                fallback += "，已回退为 MP3 保存。"
            } else if result.transcoded && result.ext == ".flac" {
                fallback += "，已将原始音频转换为 FLAC 保存。"
            } else {
                fallback += "，已按实际格式保存。"
            }
            appendLog(fallback)
        }

        if result.ext == ".flac" {
            if result.transcoded {
                let source = result.sourceExt.isEmpty ? "原始音频" : result.sourceExt
                appendLog("实际格式: FLAC（由 \(source) 转换，可直接播放），已写入 Vorbis Comment 标签。")
            } else {
                appendLog("实际格式: FLAC，已写入 Vorbis Comment 标签。")
            }
        } else if result.ext == ".mp3" {
            appendLog("实际格式: MP3，已写入 ID3v2.3 标签。")
        } else {
            let ext = result.ext.isEmpty ? "未知" : result.ext
            appendLog("实际格式: \(ext)，原始可播放格式，未写入标签。")
        }

        if !result.formatWarning.isEmpty {
            appendLog("提示: \(result.formatWarning)")
        }
        if result.coverEmbedded {
            appendLog("已嵌入专辑封面。")
        } else if result.coverAttempted {
            var coverMessage = "未嵌入专辑封面"
            if !result.coverError.isEmpty {
                coverMessage += "：\(result.coverError)"
            }
            appendLog(coverMessage)
        }
    }

    private func finishDownload(
        batchID: UUID,
        jobs: [Song],
        successCount: Int,
        failures: [Song],
        lastError: String?,
        retryMode: Bool
    ) {
        guard activeBatchID == batchID else {
            return
        }

        activeTask = nil
        isBusy = false
        failedSongs = failures
        let single = jobs.count == 1

        if retryMode {
            if failures.isEmpty {
                progress = .determinate(1.0)
                let summary = "重试完成: 成功 \(successCount) 首。"
                statusText = successCount == 1 ? "重试完成" : summary
                appendLog(summary)
            } else {
                progress = .determinate(successCount > 0 ? 1.0 : 0.0)
                let summary = "重试完成: 成功 \(successCount) 首，仍有 \(failures.count) 首失败。"
                statusText = summary
                appendLog(summary)
                appendLog("失败歌曲已保留，可再次点击「重试失败歌曲」。")
                presentError(summary)
            }
        } else if !single {
            if failures.isEmpty {
                progress = .determinate(1.0)
                let summary = "批量下载完成: 成功 \(successCount) 首。"
                statusText = summary
                appendLog(summary)
            } else {
                progress = .determinate(successCount > 0 ? 1.0 : 0.0)
                let summary = "批量下载完成: 成功 \(successCount) 首，失败 \(failures.count) 首。"
                statusText = summary
                appendLog(summary)
                appendLog("失败歌曲已保留，可点击「重试失败歌曲」再次尝试。")
                presentError(summary)
            }
        } else if successCount > 0 {
            progress = .determinate(1.0)
            statusText = "下载完成"
        } else {
            progress = .idle
            statusText = "下载失败"
            appendLog("失败歌曲已保留，可点击「重试失败歌曲」再次尝试。")
            presentError(lastError ?? "下载失败")
        }
    }

    private func finishCancelledDownload(batchID: UUID) {
        guard activeBatchID == batchID else {
            return
        }
        activeTask = nil
        isBusy = false
        progress = .idle
        statusText = "操作已取消"
        appendLog("下载已取消。")
    }
}
