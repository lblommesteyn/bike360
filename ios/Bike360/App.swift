import SwiftUI

@main
struct Bike360App: App {
    @StateObject private var feed = Feed(base: URL(string: UserDefaults.standard.string(forKey: "server") ?? "http://localhost:18080")!)
    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(feed)
                .preferredColorScheme(.light)
                .onAppear { feed.start() }
        }
    }
}

enum Theme {
    static let bg = Color(red: 0.914, green: 0.925, blue: 1.0)
    static let ink = Color(red: 0.071, green: 0.086, blue: 0.227)
    static let soft = Color(red: 0.29, green: 0.31, blue: 0.5)
    static let blue = Color(red: 0.184, green: 0.298, blue: 1.0)
    static let red = Color(red: 1.0, green: 0.231, blue: 0.306)
    static let amber = Color(red: 0.961, green: 0.639, blue: 0.0)
    static func color(_ s: AlarmState) -> Color {
        switch s { case .alert: red; case .caution: amber; case .lost, .waiting: soft; case .clear: blue }
    }
}
