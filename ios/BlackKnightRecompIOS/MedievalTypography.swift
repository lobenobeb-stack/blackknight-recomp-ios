import SwiftUI
import UIKit

// Medieval typography system (m41, Gabe: fix the font). One type
// scale for the whole launcher instead of ad-hoc .headline/.caption2
// mixed with serif titles:
//   - Display/headings: iOS system serif (New York) heavy/bold with
//     slight tracking -- premium medieval title feel, no bundled
//     font file to license, ship, or fail to load on device.
//   - Body/labels/buttons: clean system sans at readable sizes so
//     settings stay legible at arm's length on a phone.
//   - Every style is a Dynamic Type text style (relativeTo), so
//     larger accessibility text sizes scale the launcher instead of
//     clipping it. Nothing below .footnote; the old .caption2
//     subtitle and 0.6-opacity footnotes were the unreadable parts.
enum MedievalFont {
    // Home hero: "Sonic and the Black Knight".
    static let display = Font.system(.largeTitle, design: .serif)
        .weight(.heavy)
    // Header wordmark + panel titles + blocked-panel title.
    static let title = Font.system(.title2, design: .serif)
        .weight(.bold)
    static let heading = Font.system(.title3, design: .serif)
        .weight(.bold)
    // PLAY bar + preset/tab buttons (serif, letterspaced by caller).
    static let button = Font.system(.title3, design: .serif)
        .weight(.heavy)
    static let tab = Font.system(.subheadline, design: .serif)
        .weight(.bold)
    // Clean body: settings labels, toggles, sliders, About text.
    static let body = Font.system(.body, design: .default)
    static let bodyStrong = Font.system(.body, design: .default)
        .weight(.semibold)
    static let label = Font.system(.subheadline, design: .default)
        .weight(.medium)
    // Small print, still readable: footnote, never caption2.
    static let caption = Font.system(.footnote, design: .default)
    static let captionStrong = Font.system(.footnote, design: .default)
        .weight(.semibold)
    // Touch overlay face/shoulder labels.
    static let touchFace = Font.system(.title3, design: .rounded)
        .weight(.heavy)
    static let touchShoulder = Font.system(.footnote, design: .rounded)
        .weight(.bold)
    // FPS counter: monospaced digits, no jitter.
    static let counter = Font.system(.footnote, design: .monospaced)
        .weight(.bold)

    // Letterspacing for carved-stone headings (points).
    static let displayTracking: CGFloat = 0.5
    static let titleTracking: CGFloat = 1.2
    static let buttonTracking: CGFloat = 2.0
    static let tabTracking: CGFloat = 0.8
}

// Segmented pickers (Resolution/Aspect/...) are UIKit-backed; without
// this they render in the default grey/blue system style with tiny
// text that clashes with the medieval panels and truncates labels
// like "3x · 1920p". Called once from the App init.
func applyMedievalSegmentedStyle() {
    let seg = UISegmentedControl.appearance()
    let normal: [NSAttributedString.Key: Any] = [
        .font: UIFont.systemFont(ofSize: 13, weight: .semibold),
        .foregroundColor: UIColor(red: 0.96, green: 0.85,
                                  blue: 0.55, alpha: 1),
    ]
    let selected: [NSAttributedString.Key: Any] = [
        .font: UIFont.systemFont(ofSize: 13, weight: .bold),
        .foregroundColor: UIColor.black,
    ]
    seg.setTitleTextAttributes(normal, for: .normal)
    seg.setTitleTextAttributes(selected, for: .selected)
    seg.selectedSegmentTintColor = UIColor(red: 0.85, green: 0.65,
                                           blue: 0.15, alpha: 1)
    seg.backgroundColor = UIColor.black.withAlphaComponent(0.35)
}
