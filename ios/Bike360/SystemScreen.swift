import SwiftUI

/// What QNX is doing underneath, straight from the safety core and supervisor.
struct SystemScreen: View {
    @EnvironmentObject var feed: Feed
    var body: some View {
        let s = feed.snap
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                HStack { Text("Under the hood").font(.title2.bold()).foregroundStyle(Theme.ink); Spacer(); LinkPill() }
                Card(title: "Safety core", tint: Theme.blue) {
                    Row("Process", s.map { "pid \($0.safety.pid) · SCHED_FIFO \($0.safety.priority)" })
                    Row("CPU", s.map { "alone on CPU \($0.super.safetyCpu) of \($0.super.ncpus)" })
                    Row("Tick", s.map { $0.safety.tickSource == "qnx_timer_pulse" ? "QNX timer pulse, 10 ms" : "poll" })
                    Row("Abilities", s.map { $0.safety.lockedDown == true ? "fork, spawn, setuid locked" : "--" })
                    Row("Armed after boot", s.map { String(format: "%.2f s", $0.safety.armedSinceBootS) })
                    Row("Restarts", s.map { "\($0.super.safetyRestarts)" })
                }
                Card(title: "Dashboard sandbox", tint: Theme.red) {
                    Row("Runs as", s.map { "uid \($0.dash.sandboxUid ?? $0.dash.uid ?? -1), not root" })
                    Row("Attacks refused", s.map { "\($0.dash.sandboxRefused ?? 0) of \($0.dash.sandboxChecks ?? 0)" })
                    Row("CPU budget", s.map { "\($0.super.dashBudgetPct)% (SCHED_SPORADIC)" })
                    Row("Crash restarts", s.map { "\($0.super.dashRestarts)" })
                }
                Card(title: "Native message passing", tint: Theme.amber) {
                    Row("/dev/bike360 push", s.map { String(format: "%.0f µs median", $0.super.devNotifyUsP50 ?? 0) })
                    Row("Client wake-up", s.map { String(format: "%.0f µs median", $0.super.devWakeUsP50 ?? 0) })
                    Row("Storm worst delay", s.map { $0.safety.loopLateMaxLoadMs > 0 ? String(format: "%.2f ms", $0.safety.loopLateMaxLoadMs) : "no storm yet" })
                }
                Text("Break it on purpose").font(.headline).foregroundStyle(Theme.ink).padding(.top, 4)
                HStack(spacing: 10) {
                    ChaosButton(title: "Crash dashboard", icon: "bolt.fill") { await feed.post("chaos/crash") }
                    ChaosButton(title: "CPU storm 15 s", icon: "flame.fill") { await feed.post("chaos/load?s=15") }
                }
                Text("This app talks to the dashboard process. Crash it and the stream drops for a moment; the safety core keeps the alarm running on its own CPU.")
                    .font(.footnote).foregroundStyle(Theme.soft)
            }
            .padding(.horizontal, 18).padding(.top, 8).padding(.bottom, 20)
        }
    }
}

struct Card<Content: View>: View {
    let title: String; let tint: Color; @ViewBuilder let content: Content
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(title).font(.subheadline.weight(.bold)).foregroundStyle(tint)
            content
        }
        .padding(16).frame(maxWidth: .infinity, alignment: .leading)
        .background(.white, in: RoundedRectangle(cornerRadius: 20, style: .continuous))
    }
}

struct Row: View {
    let k: String; let v: String?
    init(_ k: String, _ v: String?) { self.k = k; self.v = v }
    var body: some View {
        HStack { Text(k).foregroundStyle(Theme.soft); Spacer(); Text(v ?? "--").fontWeight(.semibold).foregroundStyle(Theme.ink).monospacedDigit() }
            .font(.subheadline)
    }
}

struct ChaosButton: View {
    let title: String; let icon: String; let action: () async -> Void
    var body: some View {
        Button { Task { await action() } } label: {
            Label(title, systemImage: icon).font(.subheadline.weight(.semibold))
                .frame(maxWidth: .infinity).padding(.vertical, 14)
                .background(Theme.red.opacity(0.12), in: RoundedRectangle(cornerRadius: 16))
                .foregroundStyle(Theme.red)
        }
    }
}
