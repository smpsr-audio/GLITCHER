import SwiftUI

struct ContentView: View {
    @ObservedObject var audio: StandaloneAudio

    var body: some View {
        GLITCHEREditor(controls: audio.controls)
            .preferredColorScheme(.dark)
            .fileImporter(isPresented: $audio.showImporter,
                          allowedContentTypes: [.audio],
                          allowsMultipleSelection: false) { result in
                audio.importFile(result)
            }
    }
}
