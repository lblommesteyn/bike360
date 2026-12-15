import SwiftUI

enum Tab: Hashable { case radar, passes, system }

struct ContentView: View {
    @EnvironmentObject var feed: Feed
    @State private var tab: Tab = .radar
    var body: some View {
        ZStack(alignment: .top) {
            Theme.bg.ignoresSafeArea()
            TabView(selection: $tab) {
                RadarScreen().background(Theme.bg).tag(Tab.radar).tabItem { Label("Radar", systemImage: "dot.radiowaves.left.and.right") }
                PassesScreen().background(Theme.bg).tag(Tab.passes).tabItem { Label("Passes", systemImage: "list.bullet.rectangle") }
                SystemScreen().background(Theme.bg).tag(Tab.system).tabItem { Label("QNX", systemImage: "cpu") }
            }
            .tint(Theme.blue)
            if let b = feed.banner {
                Text(b)
                    .font(.footnote.weight(.semibold)).foregroundStyle(.white)
                    .padding(.horizontal, 14).padding(.vertical, 10)
                    .background(Theme.ink.opacity(0.92), in: RoundedRectangle(cornerRadius: 14))
                    .padding(.horizontal, 16).padding(.top, 6)
                    .transition(.move(edge: .top).combined(with: .opacity))
            }
        }
        .animation(.spring(duration: 0.35), value: feed.banner)
        .task { await Director.run(feed: feed, tab: $tab) }
    }
}

/// Header pill: is the live QNX stream connected?
struct LinkPill: View {
    @EnvironmentObject var feed: Feed
    var body: some View {
        HStack(spacing: 6) {
            Circle().fill(feed.connected ? Color.green : Theme.amber).frame(width: 8, height: 8)
            Text(feed.connected ? "QNX 8.0 · live" : "dashboard restarting…").font(.caption.weight(.semibold))
        }
        .foregroundStyle(.white)
        .padding(.horizontal, 12).padding(.vertical, 6)
        .background(Theme.ink, in: Capsule())
    }
}
