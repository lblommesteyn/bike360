import Foundation
import UIKit

/// Live connection to the QNX dashboard. The dashboard is the process that is allowed to
/// crash; the safety core keeps the alarm going regardless. This client shows both.
@MainActor final class Feed: ObservableObject {
    @Published var snap: Snapshot?
    @Published var connected = false
    @Published var droppedAt: Date?
    @Published var banner: String?
    @Published var rideStart = Date()
    var base: URL

    private var lastState: AlarmState = .waiting
    private var pidBeforeDrop: Int?
    private var dashPidBeforeDrop: Int?
    private let session: URLSession = {
        let c = URLSessionConfiguration.default
        c.timeoutIntervalForRequest = 2
        c.requestCachePolicy = .reloadIgnoringLocalCacheData
        return URLSession(configuration: c)
    }()

    init(base: URL) { self.base = base }

    func start() { Task { await run() } }

    private func run() async {
        while true {
            do {
                let (bytes, resp) = try await session.bytes(from: base.appendingPathComponent("events"))
                guard (resp as? HTTPURLResponse)?.statusCode == 200 else { throw URLError(.badServerResponse) }
                for try await line in bytes.lines where line.hasPrefix("data: ") {
                    guard let data = line.dropFirst(6).data(using: .utf8) else { continue }
                    let d = JSONDecoder(); d.keyDecodingStrategy = .convertFromSnakeCase
                    if let s = try? d.decode(Snapshot.self, from: data) { receive(s) }
                }
            } catch {}
            if connected {
                connected = false
                droppedAt = Date()
                pidBeforeDrop = snap?.safety.pid
                dashPidBeforeDrop = snap?.dash.pid
            }
            try? await Task.sleep(for: .milliseconds(100))
        }
    }

    private func receive(_ s: Snapshot) {
        if !connected {
            connected = true
            if let t = droppedAt, let before = pidBeforeDrop, s.dash.pid != dashPidBeforeDrop {
                let gap = Date().timeIntervalSince(t)
                banner = s.safety.pid == before
                    ? String(format: "Dashboard restarted in %.1f s. Safety core never stopped (pid %d).", gap, s.safety.pid)
                    : String(format: "Reconnected after %.1f s.", gap)
                Task { try? await Task.sleep(for: .seconds(5)); banner = nil }
            }
            droppedAt = nil
        }
        let st = AlarmState(rawValue: s.state) ?? .waiting
        if st == .alert && lastState != .alert { UINotificationFeedbackGenerator().notificationOccurred(.warning) }
        lastState = st
        snap = s
    }

    func post(_ path: String) async {
        var r = URLRequest(url: base.appendingPathComponent(path))
        r.httpMethod = "POST"
        _ = try? await session.data(for: r)
    }
}
