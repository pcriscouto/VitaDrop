import Foundation
import CryptoKit
import Security

final class CertificateDelegate: NSObject, URLSessionDelegate, URLSessionTaskDelegate, @unchecked Sendable {
    let fingerprint: String
    let host: String
    private let lock = NSLock()
    private var pinVerified = false
    var didVerifyPin: Bool { lock.withLock { pinVerified } }
    /// Bytes of the request body written to the socket so far.
    let onSent: (@Sendable (Int64) -> Void)?
    init(host: String, fingerprint: String, onSent: (@Sendable (Int64) -> Void)? = nil) {
        self.host = host; self.fingerprint = fingerprint; self.onSent = onSent
    }
    func urlSession(_ session: URLSession, task: URLSessionTask, didSendBodyData bytesSent: Int64,
                    totalBytesSent: Int64, totalBytesExpectedToSend: Int64) {
        onSent?(totalBytesSent)
    }
    func urlSession(_ session: URLSession, didReceive challenge: URLAuthenticationChallenge,
                    completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
        guard challenge.protectionSpace.authenticationMethod == NSURLAuthenticationMethodServerTrust,
              challenge.protectionSpace.host == host,
              let trust = challenge.protectionSpace.serverTrust else {
            completionHandler(.cancelAuthenticationChallenge, nil); return
        }
        _ = SecTrustEvaluateWithError(trust, nil)
        guard let leaf = (SecTrustCopyCertificateChain(trust) as? [SecCertificate])?.first else {
            completionHandler(.cancelAuthenticationChallenge, nil); return
        }
        let digest = SHA256.hash(data: SecCertificateCopyData(leaf) as Data).hexString
        guard digest == fingerprint else { completionHandler(.cancelAuthenticationChallenge, nil); return }
        // The physically displayed QR is the trust anchor for this local self-signed certificate.
        SecTrustSetPolicies(trust, SecPolicyCreateBasicX509())
        SecTrustSetAnchorCertificates(trust, [leaf] as CFArray)
        SecTrustSetAnchorCertificatesOnly(trust, true)
        guard SecTrustEvaluateWithError(trust, nil) else { completionHandler(.cancelAuthenticationChallenge, nil); return }
        lock.withLock { pinVerified = true }
        completionHandler(.useCredential, URLCredential(trust: trust))
    }
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }
}

extension Sequence where Element == UInt8 {
    var hexString: String { map { String(format: "%02x", $0) }.joined() }
}

struct TransferClient: Sendable {
    /// Block size every receiver accepts; also the hashing chunk on the iPhone.
    static let blockSize = 4 * 1024 * 1024
    /// Upper bound for receivers that announce larger blocks: fewer TLS handshakes.
    static let largeBlockSize = 32 * 1024 * 1024
    static let fileLimit = UInt64(UInt32.max)
    let device: PairedDevice
    var version: Int = 1

    func authorizedClient() async throws -> TransferClient {
        struct SessionStatus: Decodable { let active: Bool }
        do {
            let data = try await request("POST", path: "/v2/session")
            let status = try JSONDecoder().decode(SessionStatus.self, from: data)
            guard status.active else { throw TransferError.invalidReply }
            return TransferClient(device: device, version: 2)
        } catch TransferError.remote(404) {
            return self
        }
    }

    /// True when the console at this address holds the paired certificate. The
    /// token is sent only after the pin matches; any HTTP reply proves it.
    func provesIdentity() async throws -> Bool {
        do { _ = try await request("GET", path: "/v2/session") }
        catch is TransferError { return true }
        return true
    }

    func trash() async throws -> [TrashItem] {
        var items: [TrashItem] = [], offset = 0
        while true {
            let page = try JSONDecoder().decode(TrashPage.self, from: await request("GET", path: "/v2/trash", headers: ["X-Offset": String(offset)]))
            items += page.entries
            guard page.more, page.next > offset else { return items.sorted { $0.days > $1.days } }
            offset = page.next
        }
    }
    func moveToTrash(_ path: String, id: String) async throws {
        _ = try await request("POST", path: "/v2/trash", headers: ["X-Remote-Path": path.utf8.hexString, "X-Operation-ID": id])
    }
    func restoreTrashed(_ id: String) async throws { _ = try await request("POST", path: "/v2/trash/" + id) }
    func removeTrashed(_ id: String) async throws { _ = try await request("DELETE", path: "/v2/trash/" + id) }
    func emptyTrash() async throws { _ = try await request("DELETE", path: "/v2/trash") }

    /// Answers only after someone at the Vita accepts and the app is installed.
    func install(_ path: String, hash: String) async throws -> InstalledApp {
        let data = try await request("POST", path: "/v2/install", headers: ["X-Remote-Path": path.utf8.hexString, "X-File-SHA256": hash])
        return try JSONDecoder().decode(InstalledApp.self, from: data)
    }

    func endSession() async throws {
        _ = try await request("DELETE", path: "/v2/session")
    }

    static func pair(_ descriptor: PairingDescriptor) async throws -> PairedDevice {
        let temporary = PairedDevice(host: descriptor.host, port: descriptor.port,
                                     fingerprint: descriptor.fingerprint, token: "")
        let client = TransferClient(device: temporary)
        let data = try await client.request("POST", path: "/v1/pair", authorization: "Pair \(descriptor.secret)")
        struct Reply: Decodable { let token: String }
        guard let reply = try? JSONDecoder().decode(Reply.self, from: data) else {
            throw TransferError.invalidHTTPReply("JSON recebido, mas a credencial de pareamento está ausente ou inválida.")
        }
        guard PairingDescriptor.isHex(reply.token, count: 64) else { throw TransferError.invalidReply }
        return PairedDevice(host: descriptor.host, port: descriptor.port, fingerprint: descriptor.fingerprint, token: reply.token)
    }

    private func request(_ method: String, path: String, headers: [String: String] = [:],
                         data: Data? = nil, authorization: String? = nil, binary: Bool = false,
                         onSent: (@Sendable (Int64) -> Void)? = nil) async throws -> Data {
        var components = URLComponents()
        components.scheme = "https"
        components.host = device.host
        components.port = device.port
        components.path = path
        guard let url = components.url else { throw TransferError.invalidPairing }
        var request = URLRequest(url: url)
        request.httpMethod = method
        request.setValue("application/json", forHTTPHeaderField: "Accept")
        let verifiesDisk = path.hasSuffix("/finish") || path == "/v2/file" || path == "/v2/install" ||
            path == "/v2/mutations" || (!path.hasSuffix("/data") && path.contains("/transfers/"))
        // Asking whether a console is there must not take minutes.
        let timeout: TimeInterval = verifiesDisk ? 2400 : method == "GET" && path == "/v2/session" ? 10 : 125
        request.timeoutInterval = timeout
        request.setValue(authorization ?? "Bearer \(device.token)", forHTTPHeaderField: "Authorization")
        for (name, value) in headers { request.setValue(value, forHTTPHeaderField: name) }
        let config = URLSessionConfiguration.ephemeral
        // A first local-network request can be temporarily denied while iOS is displaying its privacy alert.
        config.waitsForConnectivity = path == "/v1/pair"
        config.timeoutIntervalForRequest = timeout
        // A 32 MiB block on a weak signal can take minutes; idle time stays bounded above.
        config.timeoutIntervalForResource = path.hasSuffix("/data") ? 1800 : timeout + 60
        let verifier = CertificateDelegate(host: device.host, fingerprint: device.fingerprint, onSent: onSent)
        let session = URLSession(configuration: config, delegate: verifier, delegateQueue: nil)
        defer { session.invalidateAndCancel() }
        let (body, response): (Data, URLResponse)
        if let data { (body, response) = try await session.upload(for: request, from: data) }
        else { (body, response) = try await session.data(for: request) }
        guard let http = response as? HTTPURLResponse else { throw TransferError.invalidReply }
        let expected = http.expectedContentLength
        let mime = http.mimeType ?? "indefinido"
        let validJSON = (try? JSONSerialization.jsonObject(with: body)) != nil
        let info = "HTTP \(http.statusCode); \(body.count)/\(expected) bytes; tipo \(mime); certificado \(verifier.didVerifyPin ? "verificado" : "não verificado"); JSON \(validJSON ? "válido" : "inválido")."
        guard verifier.didVerifyPin, http.url?.host == device.host, http.url?.port == device.port else {
            throw TransferError.invalidHTTPReply(info)
        }
        if http.statusCode == 403 {
            struct Denial: Decodable { let error: String }
            let reason = (try? JSONDecoder().decode(Denial.self, from: body))?.error ?? ""
            throw TransferError.denied(reason)
        }
        if http.statusCode == 422, path == "/v2/install",
           let refusal = try? JSONDecoder().decode(InstallRefusal.self, from: body) { throw TransferError.install(refusal) }
        guard http.statusCode == 200 else { throw TransferError.remote(http.statusCode) }
        if binary {
            guard mime == "application/octet-stream", expected == Int64(body.count) else { throw TransferError.invalidReply }
            return body
        }
        guard !body.isEmpty, validJSON, mime == "application/json", expected < 0 || expected == Int64(body.count) else {
            throw TransferError.invalidHTTPReply(info)
        }
        return body
    }

    private func status(_ data: Data, record: TransferRecord) throws -> RemoteStatus {
        let state = try JSONDecoder().decode(RemoteStatus.self, from: data)
        guard state.size == record.size, state.offset <= state.size, !state.complete || state.offset == state.size else { throw TransferError.invalidReply }
        return state
    }
    private func path(_ record: TransferRecord) throws -> String {
        guard PairingDescriptor.isHex(record.id, count: 32), PairingDescriptor.isHex(record.sha256, count: 64) else { throw TransferError.invalidReply }
        if let expected = record.receiverFingerprint, expected != device.fingerprint { throw TransferError.differentDevice }
        return "/v\(version)/transfers/\(record.id)"
    }
    func query(_ record: TransferRecord) async throws -> RemoteStatus {
        try status(await request("GET", path: path(record)), record: record)
    }
    func declare(_ record: TransferRecord) async throws -> RemoteStatus {
        var headers = ["X-File-Name": record.name.utf8.hexString,
                       "X-File-Size": String(record.size), "X-File-SHA256": record.sha256]
        if let destination = record.destination {
            guard version == 2 else { throw TransferError.remote(404) }
            headers["X-Remote-Path"] = destination.utf8.hexString
        }
        if let hash = record.replaceHash { headers["X-Replace-SHA256"] = hash }
        return try status(await request("PUT", path: path(record), headers: headers), record: record)
    }

    func directories(_ path: String, offset: Int = 0) async throws -> DirectoryPage {
        let data = try await request("GET", path: "/v2/directories", headers: [
            "X-Remote-Path": path.utf8.hexString, "X-Offset": String(offset)
        ])
        return try JSONDecoder().decode(DirectoryPage.self, from: data)
    }

    func relocate(_ record: TransferRecord, to location: String) async throws {
        _ = try await request("POST", path: "/v2/transfers/\(record.id)/location",
                              headers: ["X-Remote-Path": location.utf8.hexString])
    }

    func locate(_ record: TransferRecord, roots: [String] = ["ux0:", "uma0:", "ur0:"]) async throws -> [String] {
        if let info = try? await fileInfo(record.remotePath), info.sha256 == record.sha256, info.size == record.size {
            return [record.remotePath]
        }
        var matches: [String] = [], folders = roots
        while let folder = folders.popLast() {
            try Task.checkCancellation()
            var offset = 0
            while true {
                let page: DirectoryPage
                do { page = try await directories(folder, offset: offset) }
                catch TransferError.remote(404) { break }
                catch TransferError.denied(_) { throw TransferError.denied("session_required") }
                for entry in page.entries {
                    try Task.checkCancellation()
                    let child = folder + "/" + entry.name
                    if entry.directory { folders.append(child) }
                    else if entry.size == record.size,
                            let info = try? await fileInfo(child), info.sha256 == record.sha256 {
                        matches.append(child)
                    }
                }
                if !page.more { break }
                offset = page.next
            }
        }
        return matches
    }

    func fileInfo(_ path: String) async throws -> RemoteFileInfo {
        let bytes = try await request("GET", path: "/v2/file", headers: ["X-Remote-Path": path.utf8.hexString])
        return try JSONDecoder().decode(RemoteFileInfo.self, from: bytes)
    }

    func mutate(_ operation: String, id: String, source: String, target: String?, hash: String) async throws {
        var headers = ["X-Remote-Path": source.utf8.hexString, "X-Operation": operation,
                       "X-Operation-ID": id, "X-File-SHA256": hash]
        if let target { headers["X-Target-Path"] = target.utf8.hexString }
        _ = try await request("POST", path: "/v2/mutations", headers: headers)
    }

    func download(_ source: String, to file: URL) async throws {
        let info = try await fileInfo(source)
        guard FileManager.default.createFile(atPath: file.path, contents: nil) else { throw TransferError.fileChanged }
        let output = try FileHandle(forWritingTo: file)
        do {
            var offset: UInt64 = 0
            var sha = SHA256()
            while offset < info.size {
                try Task.checkCancellation()
                let bytes = try await request("GET", path: "/v2/read", headers: [
                    "X-Remote-Path": source.utf8.hexString, "X-Offset": String(offset)
                ], binary: true)
                guard !bytes.isEmpty, UInt64(bytes.count) <= info.size - offset else { throw TransferError.invalidReply }
                try output.write(contentsOf: bytes)
                sha.update(data: bytes)
                offset += UInt64(bytes.count)
            }
            try output.synchronize()
            try output.close()
            guard sha.finalize().hexString == info.sha256 else { throw TransferError.fileChanged }
        } catch {
            try? output.close()
            try? FileManager.default.removeItem(at: file)
            throw error
        }
    }

    func removeEmptyDirectory(_ path: String) async throws {
        _ = try await request("DELETE", path: "/v2/directories", headers: ["X-Remote-Path": path.utf8.hexString])
    }

    func makeDirectory(_ path: String) async throws {
        _ = try await request("POST", path: "/v2/directories", headers: ["X-Remote-Path": path.utf8.hexString])
    }
    func append(_ bytes: Data, offset: UInt64, record: TransferRecord,
                onSent: (@Sendable (Int64) -> Void)? = nil) async throws -> RemoteStatus {
        try status(await request("PUT", path: path(record) + "/data", headers: ["X-Offset": String(offset)],
                                 data: bytes, onSent: onSent), record: record)
    }
    func finish(_ record: TransferRecord) async throws -> RemoteStatus {
        try status(await request("POST", path: path(record) + "/finish"), record: record)
    }
    func discard(_ record: TransferRecord) async throws {
        do { _ = try await request("DELETE", path: path(record)) }
        catch TransferError.remote(404) { return }
    }

    func discardPreservingDelivery(_ record: TransferRecord) async throws {
        do { if try await query(record).complete { return } }
        catch TransferError.remote(404) { return }
        catch TransferError.remote(500) { /* A damaged partial can still be removed. */ }
        catch TransferError.remote(409) { /* A conflicting destination remains protected by the receiver. */ }
        do { try await discard(record) }
        catch TransferError.remote(409) { if try await query(record).complete { return }; throw TransferError.remote(409) }
    }

    func sendResuming(_ record: TransferRecord, file: URL,
                      progress: @escaping @Sendable (RemoteStatus) async -> Void) async throws -> RemoteStatus {
        var attempt = 0
        while true {
            try Task.checkCancellation()
            do {
                let active = try await authorizedClient()
                return try await active.send(record, file: file, progress: progress)
            } catch let error as URLError where TransferError.isUnreachable(error) {
                guard attempt < 6 else { throw error }
                attempt += 1
                try await Task.sleep(for: .seconds(min(10, 1 << attempt)))
            } catch TransferError.denied("session_required") {
                guard attempt < 6 else { throw TransferError.denied("session_required") }
                attempt += 1
                try await Task.sleep(for: .seconds(1))
            }
        }
    }

    func send(_ record: TransferRecord, file: URL, stopAfter: UInt64? = nil,
              progress: @escaping @Sendable (RemoteStatus) async -> Void) async throws -> RemoteStatus {
        let attributes = try FileManager.default.attributesOfItem(atPath: file.path)
        guard (attributes[.size] as? NSNumber)?.uint64Value == record.size else { throw TransferError.fileChanged }
        var state = try await declare(record)
        await progress(state)
        if state.complete { return state }
        let input = try FileHandle(forReadingFrom: file)
        defer { try? input.close() }
        let announced = Int(min(state.blockMax ?? UInt64(Self.blockSize), UInt64(Self.largeBlockSize)))
        let block = max(Self.blockSize, announced)
        // In-flight progress inside a block, delivered in order; newest value wins.
        let (sent, feed) = AsyncStream.makeStream(of: UInt64.self, bufferingPolicy: .bufferingNewest(1))
        let reporter = Task {
            for await offset in sent { await progress(RemoteStatus(offset: offset, size: record.size, complete: false)) }
        }
        defer { feed.finish(); reporter.cancel() }
        while state.offset < record.size {
            try Task.checkCancellation()
            if let stopAfter, state.offset >= stopAfter { return state }
            try input.seek(toOffset: state.offset)
            // A stop point (used by tests) is honoured at block granularity.
            var limit = UInt64(block)
            if let stopAfter, stopAfter > state.offset { limit = min(limit, stopAfter - state.offset) }
            let count = Int(min(limit, record.size - state.offset))
            guard let bytes = try input.read(upToCount: count), bytes.count == count else { throw TransferError.fileChanged }
            let base = state.offset
            let next = try await append(bytes, offset: base, record: record) { written in
                feed.yield(base + UInt64(max(0, min(written, Int64(count)))))
            }
            guard next.offset == state.offset + UInt64(count) else { throw TransferError.invalidReply }
            state = next
            feed.yield(state.offset)
        }
        feed.finish()
        await reporter.value
        await progress(state)
        try Task.checkCancellation()
        let finished = try await finish(record)
        guard finished.complete else { throw TransferError.invalidReply }
        await progress(finished)
        return finished
    }
}

extension TransferClient: VitaRemote {
    func authorize() async throws -> any VitaRemote { try await authorizedClient() }
}
