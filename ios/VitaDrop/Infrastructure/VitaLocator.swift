import Foundation
import Network

/// Finds the paired PS Vita on the local network by Bonjour, whatever address
/// the router gave it today. The console advertises `_vitadrop._tcp` with its
/// certificate fingerprint in the TXT record; only an exact match is accepted,
/// and the connection is still pinned to that certificate afterwards.
@MainActor
final class VitaLocator {
    static let serviceType = "_vitadrop._tcp"

    struct Sighting: Equatable, Sendable {
        let host: String
        let port: Int
    }

    private var browser: NWBrowser?
    private var resolving: [NWBrowser.Result: NWConnection] = [:]
    private var matches: Set<NWBrowser.Result> = []
    private let queue = DispatchQueue(label: "VitaDrop.VitaLocator")
    private var fingerprint = ""
    private var onFound: ((Sighting) -> Void)?
    private var onLost: (() -> Void)?

    /// Calls `found` each time the console with `fingerprint` is resolved to an
    /// IPv4 address, and `lost` when it leaves the network.
    func start(fingerprint: String, found: @escaping (Sighting) -> Void, lost: @escaping () -> Void) {
        stop()
        self.fingerprint = fingerprint
        onFound = found
        onLost = lost
        let parameters = NWParameters()
        parameters.includePeerToPeer = false
        let browser = NWBrowser(for: .bonjourWithTXTRecord(type: Self.serviceType, domain: nil), using: parameters)
        // A replaced browser can still deliver a queued callback: ignore it.
        browser.browseResultsChangedHandler = { [weak self, weak browser] results, _ in
            Task { @MainActor in
                guard let self, let browser, self.browser === browser else { return }
                self.update(results)
            }
        }
        browser.stateUpdateHandler = { [weak self, weak browser] state in
            guard case .failed = state else { return }
            Task { @MainActor in
                self?.onLost?()
                try? await Task.sleep(for: .seconds(3))
                guard let self, let browser, self.browser === browser else { return }
                self.start(fingerprint: fingerprint, found: found, lost: lost)
            }
        }
        browser.start(queue: queue)
        self.browser = browser
    }

    func stop() {
        browser?.cancel()
        browser = nil
        resolving.values.forEach { $0.cancel() }
        resolving = [:]
        matches = []
    }

    private func retry(_ result: NWBrowser.Result) {
        resolving[result] = nil
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(3))
            guard let self, self.matches.contains(result), self.resolving[result] == nil else { return }
            self.resolve(result)
        }
    }

    private func update(_ results: Set<NWBrowser.Result>) {
        let matching = results.filter { Self.fingerprint(of: $0) == fingerprint }
        matches = matching
        if matching.isEmpty {
            resolving.values.forEach { $0.cancel() }
            resolving = [:]
            onLost?()
            return
        }
        for result in matching where resolving[result] == nil { resolve(result) }
    }

    nonisolated static func fingerprint(of result: NWBrowser.Result) -> String? {
        guard case .bonjour(let record) = result.metadata, let value = record["fp"] else { return nil }
        return PairingDescriptor.isHex(value, count: 64) ? value : nil
    }

    /// Bonjour gives a service name; a short TCP connection over IPv4 yields
    /// the address URLSession and the certificate pin need.
    private func resolve(_ result: NWBrowser.Result) {
        let parameters = NWParameters.tcp
        if let ip = parameters.defaultProtocolStack.internetProtocol as? NWProtocolIP.Options { ip.version = .v4 }
        let connection = NWConnection(to: result.endpoint, using: parameters)
        resolving[result] = connection
        connection.stateUpdateHandler = { [weak self, weak connection] state in
            guard let connection else { return }
            switch state {
            case .ready:
                let sighting = Self.sighting(connection.currentPath?.remoteEndpoint)
                connection.cancel()
                Task { @MainActor in
                    self?.resolving[result] = nil
                    if let sighting { self?.onFound?(sighting) }
                }
            case .failed, .waiting:
                connection.cancel()
                Task { @MainActor in self?.retry(result) }
            default: break
            }
        }
        connection.start(queue: queue)
    }

    nonisolated static func sighting(_ endpoint: NWEndpoint?) -> Sighting? {
        guard case .hostPort(let host, let port)? = endpoint, case .ipv4(let address) = host else { return nil }
        let text = String(describing: address).split(separator: "%").first.map(String.init) ?? ""
        guard PairingDescriptor.isLocalIPv4(text) else { return nil }
        return Sighting(host: text, port: Int(port.rawValue))
    }
}
