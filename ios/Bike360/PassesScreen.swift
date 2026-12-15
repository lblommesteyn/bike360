import SwiftUI

struct PassesScreen: View {
    @EnvironmentObject var feed: Feed
    var body: some View {
        let ev = feed.snap?.events ?? []
        VStack(alignment: .leading, spacing: 12) {
            HStack { Text("Close passes").font(.title2.bold()).foregroundStyle(Theme.ink); Spacer(); LinkPill() }
            Text("Every pass under 1.5 m, logged by the QNX safety core with its minimum distance and closing speed.")
                .font(.subheadline).foregroundStyle(Theme.soft)
            ScrollView {
                VStack(spacing: 10) {
                    ForEach(ev) { e in
                        HStack {
                            VStack(alignment: .leading, spacing: 3) {
                                Text(String(format: "%.2f m", e.minM)).font(.title3.bold().monospacedDigit()).foregroundStyle(e.minM < 1 ? Theme.red : Theme.ink)
                                Text(String(format: "closing %.0f km/h · %.1f s", e.peakMps * 3.6, e.durationMs / 1000)).font(.caption).foregroundStyle(Theme.soft)
                            }
                            Spacer()
                            Text(e.agoS < 60 ? String(format: "%.0f s ago", e.agoS) : String(format: "%.0f min ago", e.agoS / 60))
                                .font(.caption.weight(.semibold)).foregroundStyle(Theme.soft)
                        }
                        .padding(14)
                        .background(.white, in: RoundedRectangle(cornerRadius: 18, style: .continuous))
                    }
                }
            }
        }
        .padding(.horizontal, 18).padding(.top, 8)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
    }
}
