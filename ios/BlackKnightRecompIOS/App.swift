import SwiftUI

// BlackKnightRecomp iOS shell: Gabe's medieval crimson/gold horizontal
// launcher (Home/Display/Graphics/Controls/Settings) over the recomp
// runtime spike. No game data in this build: Play opens the Metal spike
// view + touchscreen overlay and says so plainly. Private GameData /
// generated code are injected locally on Windows in real builds; the
// launcher detects and reports that state, it never imports an ISO.
@main
struct BlackKnightRecompIOSApp: App {
    var body: some Scene {
        WindowGroup { LauncherView() }
    }
}
