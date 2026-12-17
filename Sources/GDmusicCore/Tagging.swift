import Foundation

enum AudioTagging {
    static func buildID3v23(
        title: String,
        artist: String,
        album: String,
        coverData: Data,
        coverMime: String
    ) -> Data {
        var frames = Data()
        if let frame = textFrame(id: "TIT2", text: title) {
            frames.append(frame)
        }
        if let frame = textFrame(id: "TPE1", text: artist) {
            frames.append(frame)
        }
        if let frame = textFrame(id: "TPE2", text: artist) {
            frames.append(frame)
        }
        if let frame = textFrame(id: "TALB", text: album) {
            frames.append(frame)
        }
        if let frame = pictureFrame(image: coverData, mime: coverMime) {
            frames.append(frame)
        }

        var tag = ByteWriter()
        tag.appendASCII("ID3")
        tag.append(3)
        tag.append(0)
        tag.append(0)
        tag.appendSyncSafe(UInt32(frames.count))
        tag.append(frames)
        return tag.data
    }

    static func buildFLACWithTags(
        flac: Data,
        title: String,
        artist: String,
        album: String,
        coverData: Data
    ) -> (data: Data, embedded: Bool)? {
        guard flac.count >= 8, AudioFormatDetector.hasASCII(flac, offset: 0, "fLaC") else {
            return nil
        }

        var keptBlocks: [Data] = []
        var position = 4
        var isLast = false
        var seenStreamInfo = false

        while !isLast {
            guard position + 4 <= flac.count else {
                return nil
            }

            let header = byte(flac, position)
            isLast = (header & 0x80) != 0
            let type = header & 0x7F
            let length = (Int(byte(flac, position + 1)) << 16) |
                (Int(byte(flac, position + 2)) << 8) |
                Int(byte(flac, position + 3))
            let blockStart = position
            position += 4
            guard position + length <= flac.count else {
                return nil
            }

            if !seenStreamInfo {
                guard type == 0 && length == 34 else {
                    return nil
                }
                seenStreamInfo = true
            }

            if type != 4 && type != 6 {
                let start = flac.startIndex + blockStart
                let end = flac.startIndex + position + length
                var raw = Data(flac[start..<end])
                if !raw.isEmpty {
                    raw[raw.startIndex] = raw[raw.startIndex] & 0x7F
                }
                keptBlocks.append(raw)
            }
            position += length
        }

        guard seenStreamInfo, position <= flac.count else {
            return nil
        }

        let vorbis = buildVorbisComment(title: title, artist: artist, album: album)
        let picturePayload = coverData.isEmpty ? nil : buildFLACPicture(coverData)
        let pictureBlock = picturePayload.flatMap { flacBlock(type: 6, isLast: true, payload: $0) }
        guard let vorbisBlock = flacBlock(type: 4, isLast: pictureBlock == nil, payload: vorbis) else {
            return nil
        }

        var output = ByteWriter()
        output.appendASCII("fLaC")
        for block in keptBlocks {
            output.append(block)
        }
        output.append(vorbisBlock)
        if let pictureBlock {
            output.append(pictureBlock)
        }
        output.append(Data(flac[(flac.startIndex + position)...]))
        return (output.data, pictureBlock != nil)
    }

    static func buildFLACPicture(_ image: Data) -> Data? {
        guard let info = AudioFormatDetector.detectCoverImage(image) else {
            return nil
        }

        let mimeBytes = Array(info.mime.utf8)
        var payload = ByteWriter()
        payload.appendBE32(3)
        payload.appendBE32(UInt32(mimeBytes.count))
        payload.append(mimeBytes)
        payload.appendBE32(0)
        payload.appendBE32(info.width)
        payload.appendBE32(info.height)
        payload.appendBE32(info.depth)
        payload.appendBE32(0)
        guard let imageLength = UInt32(exactly: image.count) else {
            return nil
        }
        payload.appendBE32(imageLength)
        payload.append(image)
        guard payload.data.count <= 0xFFFFFF else {
            return nil
        }
        return payload.data
    }

    private static func buildVorbisComment(title: String, artist: String, album: String) -> Data {
        var comments: [(String, String)] = []
        let cleanTitle = sanitizeTagText(title)
        let cleanArtist = sanitizeTagText(artist)
        let cleanAlbum = sanitizeTagText(album)
        if !cleanTitle.isEmpty {
            comments.append(("TITLE", cleanTitle))
        }
        if !cleanArtist.isEmpty {
            comments.append(("ARTIST", cleanArtist))
            comments.append(("ALBUMARTIST", cleanArtist))
        }
        if !cleanAlbum.isEmpty {
            comments.append(("ALBUM", cleanAlbum))
        }
        comments.append(("ENCODER", "GDmusic"))

        let vendorBytes = Array("GDmusic 1.0".utf8)
        var output = ByteWriter()
        output.appendLE32(UInt32(vendorBytes.count))
        output.append(vendorBytes)
        output.appendLE32(UInt32(comments.count))
        for (key, value) in comments {
            let line = Array("\(key)=\(value)".utf8)
            output.appendLE32(UInt32(line.count))
            output.append(line)
        }
        return output.data
    }

    private static func textFrame(id: String, text: String) -> Data? {
        guard id.utf8.count == 4 else {
            return nil
        }
        let clean = sanitizeTagText(text)
        let encoded = clean.data(using: .utf16LittleEndian) ?? Data()
        var payload = ByteWriter()
        payload.append(0x01)
        payload.append(0xFF)
        payload.append(0xFE)
        payload.append(encoded)
        payload.append(0x00)
        payload.append(0x00)

        var frame = ByteWriter()
        frame.appendASCII(id)
        guard let size = UInt32(exactly: payload.data.count) else {
            return nil
        }
        frame.appendBE32(size)
        frame.append(0x00)
        frame.append(0x00)
        frame.append(payload.data)
        return frame.data
    }

    private static func pictureFrame(image: Data, mime: String) -> Data? {
        guard !image.isEmpty, !mime.isEmpty else {
            return nil
        }
        var payload = ByteWriter()
        payload.append(0x00)
        payload.appendASCII(mime)
        payload.append(0x00)
        payload.append(0x03)
        payload.append(0x00)
        payload.append(image)

        var frame = ByteWriter()
        frame.appendASCII("APIC")
        guard let size = UInt32(exactly: payload.data.count) else {
            return nil
        }
        frame.appendBE32(size)
        frame.append(0x00)
        frame.append(0x00)
        frame.append(payload.data)
        return frame.data
    }

    private static func flacBlock(type: UInt8, isLast: Bool, payload: Data) -> Data? {
        guard payload.count <= 0xFFFFFF else {
            return nil
        }
        let length = UInt32(payload.count)
        var block = ByteWriter()
        block.append((isLast ? 0x80 : 0x00) | (type & 0x7F))
        block.append(UInt8((length >> 16) & 0xFF))
        block.append(UInt8((length >> 8) & 0xFF))
        block.append(UInt8(length & 0xFF))
        block.append(payload)
        return block.data
    }

    private static func sanitizeTagText(_ text: String) -> String {
        String(text.filter { character in
            character != "\0" && character != "\r" && character != "\n"
        })
    }

    private static func byte(_ data: Data, _ offset: Int) -> UInt8 {
        data[data.startIndex + offset]
    }
}

private struct ByteWriter {
    var data = Data()

    mutating func append(_ value: UInt8) {
        data.append(value)
    }

    mutating func append(_ bytes: [UInt8]) {
        data.append(contentsOf: bytes)
    }

    mutating func append(_ other: Data) {
        data.append(contentsOf: other)
    }

    mutating func appendASCII(_ text: String) {
        data.append(contentsOf: Array(text.utf8))
    }

    mutating func appendBE16(_ value: UInt16) {
        append(UInt8((value >> 8) & 0xFF))
        append(UInt8(value & 0xFF))
    }

    mutating func appendBE24(_ value: UInt32) {
        append(UInt8((value >> 16) & 0xFF))
        append(UInt8((value >> 8) & 0xFF))
        append(UInt8(value & 0xFF))
    }

    mutating func appendBE32(_ value: UInt32) {
        append(UInt8((value >> 24) & 0xFF))
        append(UInt8((value >> 16) & 0xFF))
        append(UInt8((value >> 8) & 0xFF))
        append(UInt8(value & 0xFF))
    }

    mutating func appendLE32(_ value: UInt32) {
        append(UInt8(value & 0xFF))
        append(UInt8((value >> 8) & 0xFF))
        append(UInt8((value >> 16) & 0xFF))
        append(UInt8((value >> 24) & 0xFF))
    }

    mutating func appendSyncSafe(_ value: UInt32) {
        append(UInt8((value >> 21) & 0x7F))
        append(UInt8((value >> 14) & 0x7F))
        append(UInt8((value >> 7) & 0x7F))
        append(UInt8(value & 0x7F))
    }
}
