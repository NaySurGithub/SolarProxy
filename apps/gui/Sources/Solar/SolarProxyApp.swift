import DefaultBackend
import Foundation
import SwiftCrossUI

@main
struct SolarApp: App {
    @State var engine: SolarEngine? = try? SolarEngine()

    init() {
        Logo.applyAppIcon()
    }

    var body: some Scene {
        WindowGroup("Solar") {
            if let engine {
                RootView(engine: engine)
            } else {
                VStack(spacing: 12) {
                    LogoMark(size: 56)
                    Text(t("Solar could not start")).font(.system(size: 17, weight: .semibold))
                        .foregroundColor(Theme.primaryText)
                    Text(t("Build the engine first: cmake --preset gui && cmake --build --preset gui"))
                        .font(.system(size: 13))
                        .foregroundColor(Theme.secondaryText)
                }
                .padding(28)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(Theme.background)
            }
        }
        .defaultSize(width: 1080, height: 720)
    }
}

enum Destination: CaseIterable {
    case play, modules, account, log, settings

    var title: String {
        switch self {
            case .play: t("Play")
            case .modules: t("Modules")
            case .account: t("Account")
            case .log: t("Log")
            case .settings: t("Settings")
        }
    }

    var icon: Icon.Kind {
        switch self {
            case .play: .play
            case .modules: .modules
            case .account: .account
            case .log: .log
            case .settings: .settings
        }
    }
}

struct RootView: View {
    var engine: SolarEngine
    @State var destination = Destination.play

    var body: some View {
        HStack(spacing: 0) {
            Sidebar(engine: engine, destination: $destination)
                .frame(width: 232)
                .frame(maxHeight: .infinity)
                .background(Theme.surface)

            Rectangle().fill(Theme.stroke).frame(width: 1).frame(maxHeight: .infinity)

            VStack(alignment: .leading, spacing: 0) {
                switch destination {
                    case .play: PlayView(engine: engine, destination: $destination)
                    case .modules: ModulesView(engine: engine)
                    case .account: AccountView(engine: engine)
                    case .log: LogView(engine: engine)
                    case .settings: SettingsView(engine: engine)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            .background(Theme.background)
        }
        .preferredColorScheme(.dark)
    }
}

struct Sidebar: View {
    var engine: SolarEngine
    var destination: Binding<Destination>

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 10) {
                LogoMark()
                Text("Solar").font(.system(size: 20, weight: .bold)).foregroundColor(Theme.primaryText)
            }
            .padding(.horizontal, 8)
            .padding(.bottom, 24)

            ForEach(Destination.allCases, id: \.self) { item in
                SidebarItem(
                    title: item.title,
                    icon: item.icon,
                    selected: destination.wrappedValue == item
                ) { destination.wrappedValue = item }
            }

            if engine.status.running {
                SidebarSession(engine: engine).padding(.top, 22)
            } else {
                ScrollView {
                    VStack(alignment: .leading, spacing: 2) {
                        if !engine.recentServers.isEmpty {
                            SidebarHeading(title: t("Recent"))
                            ForEach(Array(engine.recentServers.prefix(3)), id: \.self) { server in
                                ServerShortcut(engine: engine, title: shortened(server), address: server) {
                                    destination.wrappedValue = .account
                                }
                            }
                        }
                        SidebarHeading(title: t("Featured servers"))
                        ForEach(FeaturedServer.all, id: \.address) { server in
                            ServerShortcut(engine: engine, title: server.title, address: server.address) {
                                destination.wrappedValue = .account
                            }
                        }
                    }
                }
                .padding(.top, 10)
            }

            Spacer()

            DiscordCard().padding(.bottom, 8)

            HStack(spacing: 10) {
                ZStack {
                    Circle().fill(Theme.accentDim).frame(width: 32, height: 32)
                    Text(String((engine.currentAccount?.displayName ?? "?").prefix(1)).uppercased())
                        .font(.system(size: 13, weight: .bold))
                        .foregroundColor(Theme.accent)
                }
                VStack(alignment: .leading, spacing: 2) {
                    Text(engine.currentAccount?.displayName ?? t("No account connected"))
                        .font(.system(size: 13, weight: .semibold))
                        .foregroundColor(Theme.primaryText)
                    HStack(spacing: 6) {
                        StatusDot(color: engine.status.color)
                        Text(engine.status.label).font(.system(size: 11)).foregroundColor(Theme.secondaryText)
                    }
                }
                Spacer()
            }
            .padding(12)
            .background(RoundedRectangle(cornerRadius: 14).fill(Theme.surfaceRaised))
            .onTapGesture { destination.wrappedValue = .account }
        }
        .padding(.horizontal, 14)
        .padding(.top, 36)
        .padding(.bottom, 16)
    }
}

struct SidebarSession: View {
    var engine: SolarEngine

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 6) {
                StatusDot(color: Theme.online)
                Text(engine.status.label).font(.system(size: 12, weight: .semibold)).foregroundColor(Theme.online)
            }
            Text(engine.status.local).font(.system(size: 14, weight: .semibold).monospaced())
                .foregroundColor(Theme.primaryText)
            Text(engine.status.remote).font(.system(size: 11)).foregroundColor(Theme.secondaryText)
            SecondaryButton(title: t("Disconnect"), compact: true, destructive: true) { engine.stop() }
        }
        .padding(12)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(RoundedRectangle(cornerRadius: 14).fill(Theme.surfaceRaised))
    }
}

struct SidebarHeading: View {
    let title: String

    var body: some View {
        Text(title)
            .font(.system(size: 12, weight: .semibold))
            .foregroundColor(Theme.secondaryText)
            .padding(.horizontal, 12)
            .padding(.top, 16)
            .padding(.bottom, 6)
    }
}

private func shortened(_ address: String) -> String {
    address.hasSuffix(":19132") ? String(address.dropLast(6)) : address
}

struct ServerShortcut: View {
    var engine: SolarEngine
    let title: String
    let address: String
    let needAccount: () -> Void
    @State var hovering = false

    var body: some View {
        HStack(spacing: 10) {
            if let icon = FeaturedServer.icons[address] {
                Image(icon).resizable().frame(width: 22, height: 22).cornerRadius(6)
            } else {
                ZStack {
                    RoundedRectangle(cornerRadius: 6).fill(Theme.accentDim).frame(width: 22, height: 22)
                    Icon(.globe, color: Theme.accent).frame(width: 13, height: 13)
                }
            }
            Text(title)
                .font(.system(size: 13))
                .foregroundColor(hovering ? Theme.primaryText : Theme.secondaryText)
            Spacer()
            if hovering {
                Icon(.play, color: Theme.accent).frame(width: 15, height: 15)
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 7)
        .background(RoundedRectangle(cornerRadius: 9).fill(hovering ? Theme.surfaceRaised : Theme.surface))
        .onHover { hovering = $0 }
        .onTapGesture {
            if engine.currentAccount == nil { needAccount() } else { engine.connect(to: address) }
        }
    }
}

struct DiscordCard: View {
    static let invite = "https://discord.gg/zP6f2MvT3k"
    static let blurple = Color(red: 0.345, green: 0.396, blue: 0.949)
    @State var hovering = false

    var body: some View {
        HStack(spacing: 10) {
            if let logo = Logo.discord {
                Image(logo).resizable().frame(width: 32, height: 32)
            } else {
                RoundedRectangle(cornerRadius: 9).fill(Self.blurple).frame(width: 32, height: 32)
            }
            VStack(alignment: .leading, spacing: 2) {
                Text(t("Join our Discord")).font(.system(size: 13, weight: .semibold)).foregroundColor(Theme.primaryText)
                Text(t("Get help, updates and proxy news.")).font(.system(size: 11)).foregroundColor(Theme.secondaryText)
            }
            Spacer()
        }
        .padding(12)
        .background(
            RoundedRectangle(cornerRadius: 14)
                .fill(hovering ? Color(red: 0.345, green: 0.396, blue: 0.949, opacity: 0.22)
                    : Color(red: 0.345, green: 0.396, blue: 0.949, opacity: 0.12))
        )
        .onHover { hovering = $0 }
        .onTapGesture { openURL(Self.invite) }
    }
}

struct SidebarItem: View {
    let title: String
    let icon: Icon.Kind
    let selected: Bool
    let action: () -> Void
    @State var hovering = false

    var body: some View {
        HStack(spacing: 12) {
            Icon(icon, color: selected ? Theme.accent : Theme.secondaryText).frame(width: 18, height: 18)
            Text(title)
                .font(.system(size: 14, weight: selected ? .semibold : .medium))
                .foregroundColor(selected || hovering ? Theme.primaryText : Theme.secondaryText)
            Spacer()
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 9)
        .background(RoundedRectangle(cornerRadius: 10).fill(selected ? Theme.surfaceRaised : Theme.surface))
        .onHover { hovering = $0 }
        .onTapGesture(perform: action)
    }
}

struct Screen<Content: View>: View {
    @ViewBuilder var content: Content

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 26) { content }
                .padding(.horizontal, 40)
                .padding(.top, 34)
                .padding(.bottom, 40)
                .frame(maxWidth: 820, alignment: .leading)
        }
    }
}
