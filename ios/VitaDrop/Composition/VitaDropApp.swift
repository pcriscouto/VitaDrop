import SwiftUI

@main
struct VitaDropApp: App {
    @State private var store = TransferStore()
    var body: some Scene {
        WindowGroup { ContentView(store: store) }
    }
}
