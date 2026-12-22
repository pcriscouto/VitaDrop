import Foundation
import Network
import Darwin

struct LocalNetworkReport: Codable, Sendable {
    let target: String
    let connected: Bool
    let state: String
    let pathStatus: String
    let unsatisfiedReason: String?
    let interfaces: [String]
    let localIPv4: [String]
}

enum LocalNetworkProbe {
    static func check(host: String, port: Int, seconds: Double = 12) async -> LocalNetworkReport {
        await withCheckedContinuation { continuation in
            ProbeOperation(host: host, port: port, seconds: seconds, continuation: continuation).start()
        }
    }

    private final class ProbeOperation: @unchecked Sendable {
        private let queue = DispatchQueue(label: "VitaDrop.LocalNetworkProbe")
        private let connection: NWConnection
        private let target: String
        private let seconds: Double
        private var continuation: CheckedContinuation<LocalNetworkReport, Never>?
        private var lastState = "Waiting"

        init(host: String, port: Int, seconds: Double, continuation: CheckedContinuation<LocalNetworkReport, Never>) {
            connection = NWConnection(host: NWEndpoint.Host(host), port: NWEndpoint.Port(rawValue: UInt16(port))!, using: .tcp)
            self.seconds = seconds
            target = "\(host):\(port)"
            self.continuation = continuation
        }

        func start() {
            connection.stateUpdateHandler = { [self] state in
                switch state {
                case .ready: finish(connected: true, state: "Ready")
                case .waiting(let error): lastState = "Waiting: \(error)"
                case .failed(let error): finish(connected: false, state: "Failed: \(error)")
                case .cancelled: finish(connected: false, state: "Cancelled")
                default: break
                }
            }
            connection.start(queue: queue)
            queue.asyncAfter(deadline: .now() + seconds) { [self] in
                finish(connected: false, state: lastState)
            }
        }

        private func finish(connected: Bool, state: String) {
            guard let continuation else { return }
            self.continuation = nil
            let path = connection.currentPath
            let report = LocalNetworkReport(target: target, connected: connected, state: state,
                                            pathStatus: path.map { String(describing: $0.status) } ?? "Unknown",
                                            unsatisfiedReason: path.flatMap { $0.status == .unsatisfied ? String(describing: $0.unsatisfiedReason) : nil },
                                            interfaces: path?.availableInterfaces.map { "\($0.name):\($0.type)" } ?? [],
                                            localIPv4: Self.localIPv4Addresses())
            connection.stateUpdateHandler = nil
            connection.cancel()
            continuation.resume(returning: report)
        }

        private static func localIPv4Addresses() -> [String] {
            var addresses: UnsafeMutablePointer<ifaddrs>?
            guard getifaddrs(&addresses) == 0, let first = addresses else { return [] }
            defer { freeifaddrs(first) }
            var result: [String] = []
            var current: UnsafeMutablePointer<ifaddrs>? = first
            while let item = current {
                let interface = item.pointee
                if let address = interface.ifa_addr, address.pointee.sa_family == sa_family_t(AF_INET) {
                    var buffer = [CChar](repeating: 0, count: Int(NI_MAXHOST))
                    if getnameinfo(address, socklen_t(address.pointee.sa_len), &buffer, socklen_t(buffer.count), nil, 0, NI_NUMERICHOST) == 0 {
                        result.append("\(String(cString: interface.ifa_name)): \(String(cString: buffer))")
                    }
                }
                current = interface.ifa_next
            }
            return result
        }
    }
}
