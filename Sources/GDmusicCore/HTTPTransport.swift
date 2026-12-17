import Foundation

struct HTTPResponseData: Sendable {
    let data: Data
    let statusCode: Int
    let contentLength: Int64?
    let retryAfterSeconds: Int?
}

struct DownloadHTTPResult: Sendable {
    let statusCode: Int
    let fileSize: Int64
    let totalBytes: Int64?
    let retryAfterSeconds: Int?
}

final class HTTPTransport: @unchecked Sendable {
    static let shared = HTTPTransport()

    private let dataSession: URLSession

    private init() {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.timeoutIntervalForRequest = 30
        configuration.timeoutIntervalForResource = 120
        configuration.requestCachePolicy = .reloadIgnoringLocalCacheData
        configuration.urlCache = nil
        configuration.httpMaximumConnectionsPerHost = 6
        dataSession = URLSession(configuration: configuration)
    }

    func fetch(_ request: URLRequest) async throws -> HTTPResponseData {
        do {
            let (data, response) = try await dataSession.data(for: request)
            guard let http = response as? HTTPURLResponse else {
                throw GDError(kind: .network, message: "服务器响应无效")
            }
            return HTTPResponseData(
                data: data,
                statusCode: http.statusCode,
                contentLength: Self.parseContentLength(http.value(forHTTPHeaderField: "Content-Length")),
                retryAfterSeconds: Self.parseRetryAfter(http.value(forHTTPHeaderField: "Retry-After"))
            )
        } catch let error as GDError {
            throw error
        } catch {
            if Self.isCancellation(error) {
                throw GDError.cancelled
            }
            throw GDError(kind: .network, message: "网络错误：\(error.localizedDescription)")
        }
    }

    func download(
        request: URLRequest,
        destination: URL,
        existingSize: Int64,
        onProgress: (@Sendable (Int64, Int64?, Bool) -> Bool)?
    ) async throws -> DownloadHTTPResult {
        let downloader = StreamingDownloader(
            destination: destination,
            existingSize: existingSize,
            onProgress: onProgress
        )
        return try await withTaskCancellationHandler {
            try await downloader.run(request: request)
        } onCancel: {
            downloader.cancel()
        }
    }

    static func isCancellation(_ error: Error) -> Bool {
        if error is CancellationError {
            return true
        }
        let nsError = error as NSError
        return nsError.domain == NSURLErrorDomain && nsError.code == NSURLErrorCancelled
    }

    static func parseContentLength(_ value: String?) -> Int64? {
        guard let value else {
            return nil
        }
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let length = Int64(trimmed), length > 0 else {
            return nil
        }
        return length
    }

    static func parseRetryAfter(_ value: String?) -> Int? {
        guard let value else {
            return nil
        }
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let seconds = Int(trimmed), seconds > 0 else {
            return nil
        }
        return seconds
    }
}

private final class StreamingDownloader: NSObject, URLSessionDataDelegate, @unchecked Sendable {
    private let destination: URL
    private let existingSize: Int64
    private let onProgress: (@Sendable (Int64, Int64?, Bool) -> Bool)?
    private let lock = NSLock()

    private var continuation: CheckedContinuation<DownloadHTTPResult, Error>?
    private var session: URLSession?
    private var task: URLSessionDataTask?
    private var fileHandle: FileHandle?
    private var finished = false
    private var cancelled = false
    private var statusCode = 0
    private var retryAfterSeconds: Int?
    private var totalExpected: Int64?
    private var bytesWritten: Int64 = 0

    init(
        destination: URL,
        existingSize: Int64,
        onProgress: (@Sendable (Int64, Int64?, Bool) -> Bool)?
    ) {
        self.destination = destination
        self.existingSize = existingSize
        self.onProgress = onProgress
    }

    func run(request: URLRequest) async throws -> DownloadHTTPResult {
        try await withCheckedThrowingContinuation { continuation in
            start(request: request, continuation: continuation)
        }
    }

    func cancel() {
        lock.lock()
        cancelled = true
        let currentTask = task
        lock.unlock()
        currentTask?.cancel()
    }

    private func start(
        request: URLRequest,
        continuation: CheckedContinuation<DownloadHTTPResult, Error>
    ) {
        lock.lock()
        if cancelled {
            lock.unlock()
            continuation.resume(throwing: GDError.cancelled)
            return
        }
        self.continuation = continuation

        let configuration = URLSessionConfiguration.ephemeral
        configuration.timeoutIntervalForRequest = 30
        configuration.timeoutIntervalForResource = 3600
        configuration.requestCachePolicy = .reloadIgnoringLocalCacheData
        configuration.urlCache = nil

        let queue = OperationQueue()
        queue.maxConcurrentOperationCount = 1
        queue.name = "GDmusic.DownloadDelegate"

        let session = URLSession(configuration: configuration, delegate: self, delegateQueue: queue)
        let task = session.dataTask(with: request)
        self.session = session
        self.task = task
        lock.unlock()
        task.resume()
    }

    private func complete(_ result: Result<DownloadHTTPResult, Error>) {
        var continuation: CheckedContinuation<DownloadHTTPResult, Error>?
        var handle: FileHandle?
        var session: URLSession?

        lock.lock()
        if finished {
            lock.unlock()
            return
        }
        finished = true
        continuation = self.continuation
        self.continuation = nil
        handle = fileHandle
        fileHandle = nil
        session = self.session
        self.session = nil
        task = nil
        lock.unlock()

        try? handle?.close()
        session?.finishTasksAndInvalidate()

        guard let continuation else {
            return
        }
        switch result {
        case .success(let value):
            continuation.resume(returning: value)
        case .failure(let error):
            continuation.resume(throwing: error)
        }
    }

    func urlSession(
        _ session: URLSession,
        task: URLSessionTask,
        willPerformHTTPRedirection response: HTTPURLResponse,
        newRequest request: URLRequest,
        completionHandler: @escaping (URLRequest?) -> Void
    ) {
        var redirected = request
        if existingSize > 0 && redirected.value(forHTTPHeaderField: "Range") == nil {
            redirected.setValue("bytes=\(existingSize)-", forHTTPHeaderField: "Range")
        }
        completionHandler(redirected)
    }

    func urlSession(
        _ session: URLSession,
        dataTask: URLSessionDataTask,
        didReceive response: URLResponse,
        completionHandler: @escaping (URLSession.ResponseDisposition) -> Void
    ) {
        guard let http = response as? HTTPURLResponse else {
            completionHandler(.cancel)
            complete(.failure(GDError(kind: .network, message: "服务器响应无效")))
            return
        }

        let status = http.statusCode
        let retryAfter = HTTPTransport.parseRetryAfter(http.value(forHTTPHeaderField: "Retry-After"))
        statusCode = status
        retryAfterSeconds = retryAfter

        guard status == 200 || status == 206 else {
            completionHandler(.cancel)
            complete(.failure(GDError(
                kind: .http,
                message: "服务器返回 HTTP \(status)",
                statusCode: status,
                retryAfterSeconds: retryAfter
            )))
            return
        }

        let contentLength = Self.positiveInt64(http.value(forHTTPHeaderField: "Content-Length"))
        var append = false
        var writeOffset: Int64 = 0
        var expectedTotal: Int64?

        if status == 206 {
            guard let rangeHeader = http.value(forHTTPHeaderField: "Content-Range"),
                  let range = Self.parseContentRange(rangeHeader) else {
                completionHandler(.cancel)
                complete(.failure(GDError(kind: .network, message: "服务器返回的断点范围无法解析")))
                return
            }

            if existingSize > 0 {
                if range.start != existingSize {
                    if range.start == 0 {
                        append = false
                        writeOffset = 0
                    } else {
                        completionHandler(.cancel)
                        complete(.failure(GDError(kind: .network, message: "服务器返回的断点范围不匹配")))
                        return
                    }
                } else {
                    append = true
                    writeOffset = existingSize
                }
            } else {
                if range.start != 0 {
                    completionHandler(.cancel)
                    complete(.failure(GDError(kind: .network, message: "服务器返回的断点范围无效")))
                    return
                }
                append = false
                writeOffset = 0
            }

            if let rangeTotal = range.total {
                expectedTotal = rangeTotal
            } else if let contentLength {
                expectedTotal = writeOffset + contentLength
            }
        } else {
            append = false
            writeOffset = 0
            if let contentLength {
                expectedTotal = contentLength
            }
        }

        do {
            if append {
                let handle = try FileHandle(forWritingTo: destination)
                try handle.seekToEnd()
                fileHandle = handle
            } else {
                try? FileManager.default.removeItem(at: destination)
                guard FileManager.default.createFile(atPath: destination.path, contents: nil) else {
                    throw GDError(kind: .file, message: "无法创建下载临时文件")
                }
                fileHandle = try FileHandle(forWritingTo: destination)
            }
        } catch let error as GDError {
            completionHandler(.cancel)
            complete(.failure(error))
            return
        } catch {
            completionHandler(.cancel)
            complete(.failure(GDError(kind: .file, message: "无法打开下载临时文件：\(error.localizedDescription)")))
            return
        }

        totalExpected = expectedTotal
        bytesWritten = writeOffset

        if let onProgress,
           !onProgress(writeOffset, expectedTotal, expectedTotal != nil) {
            completionHandler(.cancel)
            complete(.failure(GDError.cancelled))
            return
        }
        completionHandler(.allow)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        lock.lock()
        let isCancelled = cancelled
        lock.unlock()
        if isCancelled {
            dataTask.cancel()
            complete(.failure(GDError.cancelled))
            return
        }

        guard let fileHandle else {
            dataTask.cancel()
            complete(.failure(GDError(kind: .file, message: "下载临时文件未打开")))
            return
        }

        do {
            try fileHandle.write(contentsOf: data)
        } catch {
            dataTask.cancel()
            complete(.failure(GDError(kind: .file, message: "写入下载临时文件失败：\(error.localizedDescription)")))
            return
        }

        bytesWritten += Int64(data.count)
        if let onProgress,
           !onProgress(bytesWritten, totalExpected, totalExpected != nil) {
            dataTask.cancel()
            complete(.failure(GDError.cancelled))
        }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        if let error {
            lock.lock()
            let wasCancelled = cancelled
            lock.unlock()
            if wasCancelled || HTTPTransport.isCancellation(error) {
                complete(.failure(GDError.cancelled))
            } else {
                complete(.failure(GDError(kind: .network, message: "网络错误：\(error.localizedDescription)")))
            }
            return
        }

        if let totalExpected, bytesWritten != totalExpected {
            complete(.failure(GDError(
                kind: .network,
                message: "下载内容大小不一致：期望 \(totalExpected) 字节，实际 \(bytesWritten) 字节"
            )))
            return
        }

        lock.lock()
        let wasCancelled = cancelled
        let finalStatus = statusCode
        let finalRetryAfter = retryAfterSeconds
        lock.unlock()

        if wasCancelled {
            complete(.failure(GDError.cancelled))
            return
        }

        complete(.success(DownloadHTTPResult(
            statusCode: finalStatus,
            fileSize: bytesWritten,
            totalBytes: totalExpected,
            retryAfterSeconds: finalRetryAfter
        )))
    }

    private static func positiveInt64(_ text: String?) -> Int64? {
        guard let text else {
            return nil
        }
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let value = Int64(trimmed), value > 0 else {
            return nil
        }
        return value
    }

    private static func parseContentRange(_ text: String) -> (start: Int64, end: Int64, total: Int64?)? {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard trimmed.lowercased().hasPrefix("bytes ") else {
            return nil
        }

        let payload = trimmed.dropFirst("bytes ".count)
        let parts = payload.split(separator: "/", maxSplits: 1, omittingEmptySubsequences: false)
        guard parts.count == 2 else {
            return nil
        }
        let bounds = parts[0].split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false)
        guard bounds.count == 2,
              let start = Int64(bounds[0]),
              let end = Int64(bounds[1]),
              start >= 0,
              end >= start else {
            return nil
        }

        let totalText = String(parts[1])
        var total: Int64?
        if totalText != "*" {
            guard let parsed = Int64(totalText), parsed >= 0 else {
                return nil
            }
            total = parsed
        }
        return (start, end, total)
    }
}
