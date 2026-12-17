import XCTest
@testable import GDmusicCore

final class GDmusicCoreTests: XCTestCase {
    func testPlaylistIDParsing() {
        XCTAssertEqual(PlaylistParser.parseNeteasePlaylistID(from: "123456"), "123456")
        XCTAssertEqual(
            PlaylistParser.parseNeteasePlaylistID(
                from: "https://music.163.com/playlist?id=98765&userid=1"
            ),
            "98765"
        )
        XCTAssertEqual(
            PlaylistParser.parseNeteasePlaylistID(
                from: "https://music.163.com/#/playlist?id=55555"
            ),
            "55555"
        )
        XCTAssertEqual(
            PlaylistParser.parseNeteasePlaylistID(
                from: "https://music.163.com/playlist/34567"
            ),
            "34567"
        )
        XCTAssertNil(PlaylistParser.parseNeteasePlaylistID(from: "not a playlist"))
    }

    func testSafeFilename() {
        XCTAssertEqual(FilenameSanitizer.safeFilename("A/B:C*D?"), "ABCD")
        XCTAssertEqual(FilenameSanitizer.safeFilename("  歌曲...  "), "歌曲")
        XCTAssertEqual(FilenameSanitizer.safeFilename("..."), "song")
        XCTAssertEqual(FilenameSanitizer.safeFilename("歌手 - 歌曲 (Live)"), "歌手 - 歌曲 (Live)")
    }

    func testStripExistingID3() {
        var data = Data([0x49, 0x44, 0x33, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05])
        data.append(Data(repeating: 0xAA, count: 5))
        data.append(Data([0xFF, 0xFB, 0x90, 0x64]))

        let stripped = AudioFormatDetector.stripExistingID3(data)
        XCTAssertEqual(Array(stripped), [0xFF, 0xFB, 0x90, 0x64])
    }

    func testAudioFormatDetection() {
        let flac = Data([0x66, 0x4C, 0x61, 0x43, 0x00, 0x00, 0x00, 0x22])
        XCTAssertEqual(AudioFormatDetector.detectFromData(flac)?.ext, ".flac")

        let mp3 = Data([0xFF, 0xFB, 0x90, 0x64])
        XCTAssertEqual(AudioFormatDetector.detectFromData(mp3)?.ext, ".mp3")

        let m4a = Data([0x00, 0x00, 0x00, 0x18, 0x66, 0x74, 0x79, 0x70, 0x4D, 0x34, 0x41, 0x20])
        XCTAssertEqual(AudioFormatDetector.detectFromData(m4a)?.ext, ".m4a")
    }

    func testURLFormatDetection() {
        XCTAssertEqual(
            AudioFormatDetector.detectFromURL("https://example.com/song.flac?token=1", bitrate: 128).ext,
            ".flac"
        )
        XCTAssertEqual(
            AudioFormatDetector.detectFromURL("https://example.com/song.mp4?token=1", bitrate: 999).ext,
            ".m4a"
        )
        let fallback = AudioFormatDetector.detectFromURL("https://example.com/download", bitrate: 999)
        XCTAssertEqual(fallback.ext, ".flac")
        XCTAssertTrue(fallback.isLossless)
    }

    func testCoverDetectionAndFLACPicture() {
        let png = makePNG()
        let info = AudioFormatDetector.detectCoverImage(png)
        XCTAssertEqual(info?.mime, "image/png")
        XCTAssertEqual(info?.width, 100)
        XCTAssertEqual(info?.height, 200)
        XCTAssertEqual(info?.depth, 24)

        let picture = AudioTagging.buildFLACPicture(png)
        XCTAssertNotNil(picture)
        XCTAssertEqual(Array((picture ?? Data()).prefix(4)), [0, 0, 0, 3])
    }

    func testSongJSONParsing() {
        let track: [String: Any] = [
            "id": 123,
            "name": "起风了",
            "artist": [
                ["name": "买辣椒也用券"],
                ["name": "另一个歌手"]
            ],
            "album": [
                "name": "专辑",
                "picUrl": "http://music.126.net/cover.jpg"
            ],
            "pic_id": "cover-1"
        ]

        let song = SongJSONParser.parse(track: track, defaultSource: "netease")
        XCTAssertEqual(song.songID, "123")
        XCTAssertEqual(song.name, "起风了")
        XCTAssertEqual(song.artist, "买辣椒也用券 & 另一个歌手")
        XCTAssertEqual(song.album, "专辑")
        XCTAssertEqual(song.coverURL, "https://music.126.net/cover.jpg")
        XCTAssertEqual(song.coverID, "cover-1")
        XCTAssertEqual(song.source, "netease")
    }

    func testID3Tagging() {
        let tag = AudioTagging.buildID3v23(
            title: "歌曲",
            artist: "歌手",
            album: "专辑",
            coverData: makePNG(),
            coverMime: "image/png"
        )
        XCTAssertEqual(Array(tag.prefix(3)), Array("ID3".utf8))
        let text = String(decoding: tag, as: UTF8.self)
        XCTAssertTrue(text.contains("TIT2"))
        XCTAssertTrue(text.contains("TPE1"))
        XCTAssertTrue(text.contains("TALB"))
        XCTAssertTrue(text.contains("APIC"))
    }

    func testFLACTagging() {
        var flac = Data([0x66, 0x4C, 0x61, 0x43, 0x80, 0x00, 0x00, 0x22])
        flac.append(Data(repeating: 0, count: 34))

        let tagged = AudioTagging.buildFLACWithTags(
            flac: flac,
            title: "测试歌曲",
            artist: "测试歌手",
            album: "测试专辑",
            coverData: makePNG()
        )
        XCTAssertNotNil(tagged)
        XCTAssertEqual(Array((tagged?.data ?? Data()).prefix(4)), Array("fLaC".utf8))
        XCTAssertEqual(tagged?.embedded, true)

        let output = tagged?.data ?? Data()
        let utf8Text = String(decoding: output, as: UTF8.self)
        XCTAssertTrue(utf8Text.contains("TITLE=测试歌曲"))
        XCTAssertTrue(utf8Text.contains("ARTIST=测试歌手"))
        XCTAssertTrue(utf8Text.contains("image/png"))
    }

    private func makePNG() -> Data {
        var bytes = [UInt8](repeating: 0, count: 30)
        bytes[0] = 0x89
        bytes[1] = 0x50
        bytes[2] = 0x4E
        bytes[3] = 0x47
        bytes[4] = 0x0D
        bytes[5] = 0x0A
        bytes[6] = 0x1A
        bytes[7] = 0x0A
        bytes[18] = 0x64
        bytes[22] = 0xC8
        bytes[24] = 8
        bytes[25] = 2
        return Data(bytes)
    }
}
