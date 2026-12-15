import SwiftUI

/// Launched with `-demo`, walks through the app on a timer for a hands-free recording.
/// All data is live from the QNX system; only the taps are scripted.
enum Director {
    @MainActor static func run(feed: Feed, tab: Binding<Tab>) async {
        guard ProcessInfo.processInfo.arguments.contains("-demo") else { return }
        func wait(_ s: Double) async { try? await Task.sleep(for: .seconds(s)) }
        // radar until a close pass has been on screen
        let start = Date()
        while Date().timeIntervalSince(start) < 30 {
            if feed.snap?.state == "ALERT" { await wait(2.5); break }
            await wait(0.1)
        }
        withAnimation { tab.wrappedValue = .passes }
        await wait(4)
        withAnimation { tab.wrappedValue = .system }
        await wait(5)
        await feed.post("chaos/crash")      // the dashboard process dies; the safety core doesn't
        await wait(7)
        withAnimation { tab.wrappedValue = .radar }
    }
}
