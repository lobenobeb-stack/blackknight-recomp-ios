import SwiftUI
import UIKit

// Launcher typography (m43, Gabe: font looks AI -- keep the m42
// launcher, change only the type). Clean native SF Pro Rounded
// throughout: no serif, no letterspacing/tracking anywhere, no
// bundled font file to license, ship, or fail to load.
//   - Display/headings/buttons/labels: SF Pro Rounded semibold/bold,
//     like a real iOS game launcher.
//   - Body/captions: SF Pro Rounded regular/medium so settings stay
//     legible at arm's length on a phone.
//   - Every style is a Dynamic Type text style (relativeTo), so
//     larger accessibility text sizes scale the launcher instead of
//     clipping it. Nothing below .footnote.
enum MedievalFont {
    // Home hero: "The Black Knight".
    static let display = Font.system(size: 54, design: .rounded)
        .weight(.bold)
    // Eyebrow above the hero / group titles: plain semibold, normal
    // letter spacing (no tracking modifier at any call site).
    static let eyebrow = Font.system(.footnote, design: .rounded)
        .weight(.semibold)
    // Panel titles + blocked-panel title.
    static let title = Font.system(.title2, design: .rounded)
        .weight(.semibold)
    static let heading = Font.system(.title3, design: .rounded)
        .weight(.semibold)
    // Play button + rail labels.
    static let button = Font.system(.title3, design: .rounded)
        .weight(.semibold)
    static let tab = Font.system(.footnote, design: .rounded)
        .weight(.semibold)
    // Body: settings labels, toggles, sliders, About text.
    static let body = Font.system(.body, design: .rounded)
    static let bodyStrong = Font.system(.body, design: .rounded)
        .weight(.semibold)
    static let label = Font.system(.subheadline, design: .rounded)
        .weight(.semibold)
    // Small print, still readable: footnote, never caption2.
    static let caption = Font.system(.footnote, design: .rounded)
    static let captionStrong = Font.system(.footnote, design: .rounded)
        .weight(.semibold)
    // Touch overlay face/shoulder labels.
    static let touchFace = Font.system(.subheadline, design: .rounded)
        .weight(.bold)
    static let touchShoulder = Font.system(.footnote, design: .rounded)
        .weight(.semibold)
    // FPS counter: rounded with monospaced digits, no jitter.
    static let counter = Font.system(.footnote, design: .rounded)
        .weight(.semibold)
        .monospacedDigit()
}

// Segmented pickers (Resolution/Aspect/...) are UIKit-backed; without
// this they render in the default grey/blue system style with tiny
// text that clashes with the launcher panels and truncates labels
// like "3x \u00b7 1920p". Called once from the App init. Same clean
// SF Pro Rounded semibold as the SwiftUI type above.
func applyMedievalSegmentedStyle() {
    let seg = UISegmentedControl.appearance()
    func rounded(_ weight: UIFont.Weight) -> UIFont {
        let base = UIFont.systemFont(ofSize: 13, weight: weight)
        if let descriptor = base.fontDescriptor
            .withDesign(.rounded) {
            return UIFont(descriptor: descriptor, size: 13)
        }
        return base
    }
    let normal: [NSAttributedString.Key: Any] = [
        .font: rounded(.semibold),
        .foregroundColor: UIColor(red: 0.96, green: 0.85,
                                  blue: 0.55, alpha: 1),
    ]
    let selected: [NSAttributedString.Key: Any] = [
        .font: rounded(.bold),
        .foregroundColor: UIColor.black,
    ]
    seg.setTitleTextAttributes(normal, for: .normal)
    seg.setTitleTextAttributes(selected, for: .selected)
    seg.selectedSegmentTintColor = UIColor(red: 0.85, green: 0.65,
                                           blue: 0.15, alpha: 1)
    seg.backgroundColor = UIColor.black.withAlphaComponent(0.35)
}
