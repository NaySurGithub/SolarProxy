import SwiftCrossUI

enum Theme {
    static let background = Color(red: 0.055, green: 0.059, blue: 0.071)
    static let surface = Color(red: 0.094, green: 0.102, blue: 0.122)
    static let surfaceRaised = Color(red: 0.129, green: 0.141, blue: 0.165)
    static let stroke = Color(white: 1, opacity: 0.08)

    static let accent = Color(red: 0.98, green: 0.71, blue: 0.20)
    static let accentDim = Color(red: 0.98, green: 0.71, blue: 0.20, opacity: 0.15)

    static let online = Color(red: 0.30, green: 0.83, blue: 0.55)
    static let offline = Color(red: 0.95, green: 0.35, blue: 0.38)

    static let primaryText = Color(white: 1)
    static let secondaryText = Color(white: 1, opacity: 0.55)
}

struct Card<Content: View>: View {
    var padding = 16
    @ViewBuilder var content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 0) { content }
            .padding(padding)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(RoundedRectangle(cornerRadius: 16).fill(Theme.surface))
            .overlay { RoundedRectangle(cornerRadius: 16).stroke(Theme.stroke, style: StrokeStyle(width: 1)) }
    }
}

struct GroupedCard<Content: View>: View {
    @ViewBuilder var content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 0) { content }
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(RoundedRectangle(cornerRadius: 16).fill(Theme.surface))
            .overlay { RoundedRectangle(cornerRadius: 16).stroke(Theme.stroke, style: StrokeStyle(width: 1)) }
    }
}

struct ScreenHeader: View {
    let title: String
    var subtitle: String?

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(title).font(.system(size: 32, weight: .bold)).foregroundColor(Theme.primaryText)
            if let subtitle {
                Text(subtitle).font(.system(size: 14)).foregroundColor(Theme.secondaryText)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(.top, 4)
    }
}

struct SectionBlock<Content: View>: View {
    let title: String
    var actionTitle: String?
    var action: (() -> Void)?
    @ViewBuilder var content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text(title).font(.system(size: 15, weight: .semibold)).foregroundColor(Theme.primaryText)
                Spacer()
                if let actionTitle, let action {
                    Text(actionTitle)
                        .font(.system(size: 13, weight: .medium))
                        .foregroundColor(Theme.accent)
                        .onTapGesture(perform: action)
                }
            }
            .padding(.horizontal, 4)
            content
        }
    }
}

struct RowDivider: View {
    var body: some View {
        Rectangle().fill(Theme.stroke).frame(height: 1)
    }
}

struct SettingsRow<Trailing: View>: View {
    let label: String
    var detail: String?
    @ViewBuilder var trailing: Trailing

    var body: some View {
        HStack(spacing: 12) {
            VStack(alignment: .leading, spacing: 2) {
                Text(label).font(.system(size: 15)).foregroundColor(Theme.primaryText)
                if let detail {
                    Text(detail).font(.system(size: 12)).foregroundColor(Theme.secondaryText)
                }
            }
            Spacer()
            trailing
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 13)
    }
}

struct PrimaryButton: View {
    let title: String
    var enabled = true
    var compact = false
    let action: () -> Void
    @State var hovering = false

    var body: some View {
        HStack {
            if !compact { Spacer() }
            Text(title)
                .font(.system(size: compact ? 13 : 15, weight: .semibold))
                .foregroundColor(enabled ? Color(white: 0) : Theme.secondaryText)
            if !compact { Spacer() }
        }
        .padding(.horizontal, compact ? 14 : 16)
        .padding(.vertical, compact ? 8 : 13)
        .background(
            RoundedRectangle(cornerRadius: compact ? 10 : 14)
                .fill(enabled ? (hovering ? Color(red: 1, green: 0.77, blue: 0.32) : Theme.accent) : Theme.surfaceRaised)
        )
        .onHover { hovering = $0 }
        .onTapGesture { if enabled { action() } }
    }
}

struct SecondaryButton: View {
    let title: String
    var compact = false
    var destructive = false
    let action: () -> Void
    @State var hovering = false

    var body: some View {
        HStack {
            if !compact { Spacer() }
            Text(title)
                .font(.system(size: compact ? 13 : 15, weight: .semibold))
                .foregroundColor(destructive ? Theme.offline : Theme.primaryText)
            if !compact { Spacer() }
        }
        .padding(.horizontal, compact ? 14 : 16)
        .padding(.vertical, compact ? 8 : 13)
        .background(
            RoundedRectangle(cornerRadius: compact ? 10 : 14)
                .fill(hovering ? Color(red: 0.16, green: 0.175, blue: 0.20) : Theme.surfaceRaised)
        )
        .overlay {
            RoundedRectangle(cornerRadius: compact ? 10 : 14).stroke(Theme.stroke, style: StrokeStyle(width: 1))
        }
        .onHover { hovering = $0 }
        .onTapGesture(perform: action)
    }
}

struct InputField: View {
    let icon: Icon.Kind
    let placeholder: String
    var text: Binding<String>
    var fill = Theme.surfaceRaised

    var body: some View {
        HStack(spacing: 10) {
            Icon(icon, color: Theme.secondaryText).frame(width: 15, height: 15)
            TextField(placeholder, text: text)
                .font(.system(size: 15))
                .foregroundColor(Theme.primaryText)
        }
        .padding(.horizontal, 14)
        .padding(.vertical, 10)
        .background(RoundedRectangle(cornerRadius: 12).fill(fill))
    }
}

struct Pill: View {
    let title: String
    var selected = false
    let action: () -> Void
    @State var hovering = false

    var body: some View {
        Text(title)
            .font(.system(size: 12, weight: .medium))
            .foregroundColor(selected ? Color(white: 0) : hovering ? Theme.primaryText : Theme.secondaryText)
            .padding(.horizontal, 12)
            .padding(.vertical, 7)
            .background(Capsule().fill(selected ? Theme.accent : Theme.surfaceRaised))
            .onHover { hovering = $0 }
            .onTapGesture(perform: action)
    }
}

struct StatusDot: View {
    let color: Color

    var body: some View {
        Circle().fill(color).frame(width: 8, height: 8)
    }
}

struct EmptyCard: View {
    let icon: Icon.Kind
    let title: String
    let message: String

    var body: some View {
        Card {
            VStack(alignment: .leading, spacing: 8) {
                Icon(icon, color: Theme.accent, width: 2).frame(width: 26, height: 26)
                Text(title).font(.system(size: 16, weight: .semibold)).foregroundColor(Theme.primaryText)
                Text(message).font(.system(size: 13)).foregroundColor(Theme.secondaryText)
            }
        }
    }
}

extension ProxyStatus {
    var label: String {
        connected ? t("Connected") : running ? t("Connection ready") : t("Not connected")
    }

    var color: Color {
        connected || running ? Theme.online : Theme.secondaryText
    }
}
