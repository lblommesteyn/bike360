import SwiftUI

struct RadarScreen: View {
    @EnvironmentObject var feed: Feed
    var body: some View {
        let s = feed.snap
        let st = AlarmState(rawValue: s?.state ?? "") ?? .waiting
        VStack(spacing: 14) {
            HStack { Text("Bike360").font(.title2.bold()).foregroundStyle(Theme.ink); Spacer(); LinkPill() }
            StatusCard(state: st, range: s?.rangeM, closing: s?.closingMps ?? 0)
            RadarView(range: s?.rangeM, state: st, alertM: s?.alertM ?? 1.5, cautionM: s?.cautionM ?? 3)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            HStack(spacing: 12) {
                Stat(value: "\(s?.events.count ?? 0)", label: "close passes")
                Stat(value: s.map { String(format: "%.2f m", $0.events.map(\.minM).min() ?? 0) } ?? "--", label: "closest")
                Stat(value: s.map { String(format: "%.0f µs", $0.latency.p50Us ?? 0) } ?? "--", label: "alarm path")
            }
        }
        .padding(.horizontal, 18).padding(.top, 8).padding(.bottom, 10)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

struct StatusCard: View {
    let state: AlarmState; let range: Double?; let closing: Double
    var title: String {
        switch state {
        case .alert: return "Close pass"
        case .caution: return "Vehicle behind"
        case .clear: return "Road clear"
        case .lost: return "Sensor lost"
        case .waiting: return "Connecting"
        }
    }
    var body: some View {
        let hot = state == .alert
        VStack(alignment: .leading, spacing: 6) {
            Text(state.rawValue.replacingOccurrences(of: "_", with: " "))
                .font(.caption.weight(.bold)).tracking(1.2)
                .foregroundStyle(hot ? .white.opacity(0.85) : Theme.color(state))
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                if let r = range, state == .alert || state == .caution {
                    Text(String(format: "%.1f", r)).font(.system(size: 56, weight: .bold, design: .rounded)).contentTransition(.numericText())
                    Text("m behind").font(.title3.weight(.semibold))
                } else {
                    Text(title).font(.system(size: 34, weight: .bold, design: .rounded))
                }
            }
            .foregroundStyle(hot ? .white : Theme.ink)
            Text(state == .alert || state == .caution ? (closing > 0.3 ? String(format: "Closing at %.0f km/h", closing * 3.6) : "Passing now. Hold your line.") : state == .lost ? "No data from the sensor. Never shown as clear." : "Nothing within 4.5 m behind you")
                .font(.subheadline).foregroundStyle(hot ? .white.opacity(0.9) : Theme.soft)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(20)
        .background(hot ? Theme.red : .white, in: RoundedRectangle(cornerRadius: 26, style: .continuous))
        .shadow(color: (hot ? Theme.red : Theme.ink).opacity(hot ? 0.35 : 0.08), radius: 18, y: 8)
        .animation(.easeOut(duration: 0.2), value: state)
    }
}

/// Top-down radar: the rider at the top, the road behind running down the screen.
struct RadarView: View {
    let range: Double?; let state: AlarmState; let alertM: Double; let cautionM: Double
    let maxM = 4.5
    var body: some View {
        TimelineView(.animation) { tl in
            Canvas { ctx, size in
                let t = tl.date.timeIntervalSinceReferenceDate
                let origin = CGPoint(x: size.width / 2, y: 40)
                let scale = (size.height - 70) / maxM
                // sensing cone
                var cone = Path()
                cone.move(to: origin)
                cone.addLine(to: CGPoint(x: origin.x - size.width * 0.42, y: size.height - 10))
                cone.addLine(to: CGPoint(x: origin.x + size.width * 0.42, y: size.height - 10))
                cone.closeSubpath()
                ctx.fill(cone, with: .linearGradient(Gradient(colors: [Theme.color(state).opacity(0.35), Theme.color(state).opacity(0.03)]),
                                                     startPoint: origin, endPoint: CGPoint(x: origin.x, y: size.height)))
                // distance rings
                for (m, label, color) in [(alertM, "\(alertM.formatted()) m", Theme.red), (cautionM, "\(cautionM.formatted()) m", Theme.amber), (maxM, "4.5 m", Theme.blue)] {
                    let r = m * scale
                    let arc = Path { p in p.addArc(center: origin, radius: r, startAngle: .degrees(35), endAngle: .degrees(145), clockwise: false) }
                    ctx.stroke(arc, with: .color(color.opacity(0.55)), style: StrokeStyle(lineWidth: 2, dash: [5, 6]))
                    ctx.draw(Text(label).font(.caption2.weight(.semibold)).foregroundColor(color), at: CGPoint(x: origin.x + r * 0.62 + 18, y: origin.y + r * 0.79))
                }
                // ping wave
                let ping = (t.truncatingRemainder(dividingBy: 1.6)) / 1.6
                let pr = ping * maxM * scale
                ctx.stroke(Path { p in p.addArc(center: origin, radius: pr, startAngle: .degrees(35), endAngle: .degrees(145), clockwise: false) },
                           with: .color(Theme.color(state).opacity(0.5 * (1 - ping))), lineWidth: 3)
                // rider
                ctx.fill(Path(ellipseIn: CGRect(x: origin.x - 13, y: origin.y - 22, width: 26, height: 26)), with: .color(Theme.blue))
                ctx.draw(Image(systemName: "bicycle"), at: CGPoint(x: origin.x, y: origin.y - 9))
                // car
                if let r = range, r > 0, r <= maxM, state == .alert || state == .caution || state == .clear {
                    let y = origin.y + r * scale
                    let car = CGRect(x: origin.x - 24, y: y - 8, width: 48, height: 72)
                    ctx.fill(Path(roundedRect: car.offsetBy(dx: 0, dy: 6), cornerRadius: 14), with: .color(.black.opacity(0.12)))
                    ctx.fill(Path(roundedRect: car, cornerRadius: 14), with: .color(.white))
                    ctx.fill(Path(roundedRect: car.insetBy(dx: 9, dy: 14).offsetBy(dx: 0, dy: -6), cornerRadius: 7), with: .color(Theme.ink.opacity(0.75)))
                    let tag = String(format: "%.1f m", r)
                    ctx.fill(Path(roundedRect: CGRect(x: origin.x + 38, y: y - 8, width: 52, height: 24), cornerRadius: 12), with: .color(Theme.color(state)))
                    ctx.draw(Text(tag).font(.caption.weight(.bold)).foregroundColor(.white), at: CGPoint(x: origin.x + 64, y: y + 4))
                }
            }
        }
    }
}

struct Stat: View {
    let value: String; let label: String
    var body: some View {
        VStack(spacing: 2) {
            Text(value).font(.headline.monospacedDigit()).foregroundStyle(Theme.ink)
            Text(label).font(.caption2).foregroundStyle(Theme.soft)
        }
        .frame(maxWidth: .infinity).padding(.vertical, 10)
        .background(.white, in: RoundedRectangle(cornerRadius: 16, style: .continuous))
    }
}
