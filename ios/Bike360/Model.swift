import Foundation

/// One snapshot from the QNX dashboard's /events stream (server-sent events, 10 per second).
struct Snapshot: Decodable {
    struct Event: Decodable, Identifiable { let id: Int; let agoS: Double; let durationMs: Double; let minM: Double; let peakMps: Double; let status: String }
    struct Latency: Decodable { let count: Int?; let p50Us: Double?; let maxUs: Double? }
    struct Safety: Decodable {
        let alive: Bool; let pid: Int; let schedFifo: Bool; let priority: Int; let frames: Int
        let loopLateMaxLoadMs: Double; let armedSinceBootS: Double
        let tickSource: String?; let lockedDown: Bool?; let notifyUp: Bool?
    }
    struct Super: Decodable {
        let safetyRestarts: Int; let dashRestarts: Int; let hogProcs: Int; let os: String
        let safetyCpu: Int; let dashBudgetPct: Int; let ncpus: Int; let partitions: String
        let devNotifyUsP50: Double?; let devWakeUsP50: Double?; let devPulses: Int?
    }
    struct Dash: Decodable { let pid: Int; let uid: Int?; let sandboxUid: Int?; let sandboxChecks: Int?; let sandboxRefused: Int?; let sandboxDetail: String? }

    let state: String
    let rangeM: Double?
    let closingMps: Double
    let alertM: Double
    let cautionM: Double
    let link: Bool
    let events: [Event]
    let latency: Latency
    let safety: Safety
    let `super`: Super
    let dash: Dash
}

enum AlarmState: String { case clear = "CLEAR", caution = "CAUTION", alert = "ALERT", lost = "SENSOR_LOST", waiting = "WAITING" }
