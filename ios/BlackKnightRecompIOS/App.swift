import SwiftUI

// BlackKnightRecomp iOS shell: Gabe's medieval crimson/gold horizontal
// launcher (Home/Display/Graphics/Controls/Settings) over the recomp
// runtime. Play opens the real game present surface (guest EFB/XFB
// via Metal, blank medieval panel when boot is blocked -- no demo
// geometry) + touchscreen overlay. Private GameData /
// generated code are injected locally on Windows in real builds; the
// launcher detects and reports that state, it never imports an ISO.
@main
struct BlackKnightRecompIOSApp: App {
    init() { applyMedievalSegmentedStyle() }
    var body: some Scene {
        WindowGroup { LauncherView() }
    }
}
