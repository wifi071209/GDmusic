import Foundation

public struct Song: Identifiable, Hashable, Codable, Sendable {
    public let songID: String
    public let source: String
    public let coverID: String
    public let coverURL: String
    public let name: String
    public let artist: String
    public let album: String

    public var id: String { "\(source)|\(songID)" }

    public init(
        songID: String,
        source: String,
        coverID: String = "",
        coverURL: String = "",
        name: String,
        artist: String,
        album: String
    ) {
        self.songID = songID
        self.source = source
        self.coverID = coverID
        self.coverURL = coverURL
        self.name = name
        self.artist = artist
        self.album = album
    }

    enum CodingKeys: String, CodingKey {
        case songID = "song_id"
        case source
        case coverID = "cover_id"
        case coverURL = "cover_url"
        case name
        case artist
        case album
    }
}

public struct QualityOption: Identifiable, Hashable, Sendable {
    public let bitrate: Int
    public let label: String

    public var id: Int { bitrate }

    public init(bitrate: Int, label: String) {
        self.bitrate = bitrate
        self.label = label
    }
}

public struct MusicSourceOption: Identifiable, Hashable, Sendable {
    public let id: String
    public let label: String
    public let initiallyAvailable: Bool
    public let availabilityText: String

    public init(id: String, label: String, initiallyAvailable: Bool, availabilityText: String) {
        self.id = id
        self.label = label
        self.initiallyAvailable = initiallyAvailable
        self.availabilityText = availabilityText
    }
}

public enum GDmusicCatalog {
    public static let defaultSourceID = "netease"

    public static let qualities: [QualityOption] = [
        QualityOption(bitrate: 128, label: "标准音质 (128kbps)"),
        QualityOption(bitrate: 192, label: "高品音质 (192kbps)"),
        QualityOption(bitrate: 320, label: "超高音质 (320kbps)"),
        QualityOption(bitrate: 999, label: "无损音质 (FLAC)")
    ]

    public static let sources: [MusicSourceOption] = [
        MusicSourceOption(id: "netease", label: "网易云音乐", initiallyAvailable: true, availabilityText: "可用"),
        MusicSourceOption(id: "joox", label: "JOOX", initiallyAvailable: true, availabilityText: "可用"),
        MusicSourceOption(id: "bilibili", label: "哔哩哔哩", initiallyAvailable: true, availabilityText: "可用"),
        MusicSourceOption(id: "tencent", label: "QQ音乐", initiallyAvailable: false, availabilityText: "暂未开放"),
        MusicSourceOption(id: "kuwo", label: "酷我音乐", initiallyAvailable: false, availabilityText: "暂未开放"),
        MusicSourceOption(id: "tidal", label: "TIDAL", initiallyAvailable: false, availabilityText: "暂未开放"),
        MusicSourceOption(id: "qobuz", label: "Qobuz", initiallyAvailable: false, availabilityText: "暂未开放"),
        MusicSourceOption(id: "apple", label: "Apple Music", initiallyAvailable: false, availabilityText: "暂未开放"),
        MusicSourceOption(id: "ytmusic", label: "YouTube Music", initiallyAvailable: false, availabilityText: "暂未开放"),
        MusicSourceOption(id: "spotify", label: "Spotify", initiallyAvailable: false, availabilityText: "暂未开放")
    ]
}

public enum SourceAvailabilityState: String, Sendable {
    case available
    case unavailable
    case busy
    case unknown

    public var baseText: String {
        switch self {
        case .available:
            return "可用（以实际搜索为准）"
        case .unavailable:
            return "暂未开放（仍可尝试搜索）"
        case .busy:
            return "暂时繁忙（请稍后重试）"
        case .unknown:
            return "未验证"
        }
    }
}

public struct PlaylistResult: Sendable {
    public let name: String
    public let songs: [Song]
    public let totalCount: Int
    public let truncated: Bool

    public init(name: String, songs: [Song], totalCount: Int, truncated: Bool) {
        self.name = name
        self.songs = songs
        self.totalCount = totalCount
        self.truncated = truncated
    }
}

public struct SongURL: Sendable {
    public let url: String
    public let size: String
    public let bitrate: String

    public init(url: String, size: String, bitrate: String) {
        self.url = url
        self.size = size
        self.bitrate = bitrate
    }
}

public struct CoverImageInfo: Equatable, Sendable {
    public let mime: String
    public let width: UInt32
    public let height: UInt32
    public let depth: UInt32

    public init(mime: String, width: UInt32, height: UInt32, depth: UInt32) {
        self.mime = mime
        self.width = width
        self.height = height
        self.depth = depth
    }
}

public struct DetectedAudioFormat: Equatable, Sendable {
    public let ext: String
    public let isLossless: Bool
    public let isPlayable: Bool
    public let recognizedByData: Bool

    public init(ext: String, isLossless: Bool, isPlayable: Bool, recognizedByData: Bool) {
        self.ext = ext
        self.isLossless = isLossless
        self.isPlayable = isPlayable
        self.recognizedByData = recognizedByData
    }
}

public struct DownloadResult: Sendable {
    public var ok: Bool
    public var error: String
    public var filePath: String
    public var url: String
    public var fileSize: String
    public var actualBitrate: String
    public var ext: String
    public var isLossless: Bool
    public var losslessFallback: Bool
    public var coverAttempted: Bool
    public var coverEmbedded: Bool
    public var transcoded: Bool
    public var coverError: String
    public var sourceExt: String
    public var formatWarning: String
    public var bytesWritten: Int64

    public init(
        ok: Bool = false,
        error: String = "",
        filePath: String = "",
        url: String = "",
        fileSize: String = "",
        actualBitrate: String = "",
        ext: String = "",
        isLossless: Bool = false,
        losslessFallback: Bool = false,
        coverAttempted: Bool = false,
        coverEmbedded: Bool = false,
        transcoded: Bool = false,
        coverError: String = "",
        sourceExt: String = "",
        formatWarning: String = "",
        bytesWritten: Int64 = 0
    ) {
        self.ok = ok
        self.error = error
        self.filePath = filePath
        self.url = url
        self.fileSize = fileSize
        self.actualBitrate = actualBitrate
        self.ext = ext
        self.isLossless = isLossless
        self.losslessFallback = losslessFallback
        self.coverAttempted = coverAttempted
        self.coverEmbedded = coverEmbedded
        self.transcoded = transcoded
        self.coverError = coverError
        self.sourceExt = sourceExt
        self.formatWarning = formatWarning
        self.bytesWritten = bytesWritten
    }
}

public struct DownloadCallbacks: Sendable {
    public var onLinkReady: (@Sendable (SongURL) -> Void)?
    public var onFormatReady: (@Sendable (DownloadResult) -> Void)?
    public var onProgress: (@Sendable (Int64, Int64?, Bool) -> Bool)?

    public init(
        onLinkReady: (@Sendable (SongURL) -> Void)? = nil,
        onFormatReady: (@Sendable (DownloadResult) -> Void)? = nil,
        onProgress: (@Sendable (Int64, Int64?, Bool) -> Bool)? = nil
    ) {
        self.onLinkReady = onLinkReady
        self.onFormatReady = onFormatReady
        self.onProgress = onProgress
    }
}

public struct GDError: Error, LocalizedError, Sendable {
    public enum Kind: String, Sendable {
        case invalidInput
        case cancelled
        case network
        case http
        case api
        case notFound
        case file
        case format
        case transcode
        case playlist
    }

    public let kind: Kind
    public let message: String
    public let statusCode: Int?
    public let retryAfterSeconds: Int?

    public var errorDescription: String? { message }

    public init(
        kind: Kind,
        message: String,
        statusCode: Int? = nil,
        retryAfterSeconds: Int? = nil
    ) {
        self.kind = kind
        self.message = message
        self.statusCode = statusCode
        self.retryAfterSeconds = retryAfterSeconds
    }

    public static var cancelled: GDError {
        GDError(kind: .cancelled, message: "操作已取消")
    }
}
