import SwiftUI

@main
struct GLITCHERApp: App {
    @StateObject private var audio = StandaloneAudio()

    var body: some Scene {
        WindowGroup {
            ContentView(audio: audio)
        }
    }
}
