import SwiftCrossUI

struct PlayView: View {
    var engine: SolarEngine
    var destination: Binding<Destination>
    @State var address = ""
    @State var port = "19132"

    var body: some View {
        Screen {
            ScreenHeader(title: t("Play"), subtitle: t("Connect, manage, and play."))

            if engine.status.running {
                SectionBlock(title: t("Connection")) { activeSession }
            } else {
                SectionBlock(title: t("Quick connect")) { connectCard }
            }

            SectionBlock(title: t("Servers")) {
                if engine.customServers.isEmpty {
                    EmptyCard(
                        icon: .bookmark,
                        title: t("No saved servers"),
                        message: t("Save an address with the bookmark to find it here.")
                    )
                } else {
                    GroupedCard {
                        ForEach(Array(engine.customServers.enumerated()), id: \.element) { index, server in
                            if index > 0 { RowDivider() }
                            ServerRow(engine: engine, address: server) { pick(server) }
                        }
                    }
                }
            }
        }
    }

    private var connectCard: some View {
        Card {
            VStack(alignment: .leading, spacing: 12) {
                HStack(spacing: 10) {
                    InputField(icon: .globe, placeholder: t("Server address"), text: $address)
                    TextField(t("Port"), text: $port)
                        .font(.system(size: 15))
                        .foregroundColor(Theme.primaryText)
                        .frame(width: 90)
                        .padding(.horizontal, 14)
                        .padding(.vertical, 10)
                        .background(RoundedRectangle(cornerRadius: 12).fill(Theme.surfaceRaised))
                    if canSave {
                        Icon(.bookmark, color: Theme.accent).frame(width: 18, height: 18)
                            .onTapGesture { engine.addServer(target) }
                    }
                }

                if !engine.recentServers.isEmpty {
                    HStack(spacing: 8) {
                        ForEach(Array(engine.recentServers.prefix(3)), id: \.self) { server in
                            Pill(title: shortened(server)) { pick(server) }
                        }
                        Spacer()
                    }
                }

                if engine.currentAccount == nil {
                    Text(t("Connect Minecraft with the device code first."))
                        .font(.system(size: 12))
                        .foregroundColor(Theme.accent)
                        .onTapGesture { destination.wrappedValue = .account }
                }

                PrimaryButton(title: engine.connecting ? t("Connecting…") : t("Connect"), enabled: canConnect) {
                    if engine.currentAccount == nil {
                        destination.wrappedValue = .account
                    } else {
                        engine.connect(to: target)
                    }
                }
            }
        }
    }

    private var activeSession: some View {
        Card {
            VStack(alignment: .leading, spacing: 16) {
                HStack(spacing: 8) {
                    StatusDot(color: Theme.online)
                    Text(engine.status.label).font(.system(size: 13, weight: .semibold)).foregroundColor(Theme.online)
                    Spacer()
                    Text(engine.status.remote).font(.system(size: 12)).foregroundColor(Theme.secondaryText)
                }

                VStack(alignment: .leading, spacing: 6) {
                    Text(t("In Minecraft, add this server and join it:"))
                        .font(.system(size: 13))
                        .foregroundColor(Theme.secondaryText)
                    Text(engine.status.local)
                        .font(.system(size: 26, weight: .semibold).monospaced())
                        .foregroundColor(Theme.primaryText)
                }
                .padding(14)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(RoundedRectangle(cornerRadius: 12).fill(Theme.surfaceRaised))

                SecondaryButton(title: t("Disconnect"), destructive: true) { engine.stop() }
            }
        }
    }

    private var target: String {
        let host = address.trimmingCharacters(in: .whitespaces)
        let number = port.trimmingCharacters(in: .whitespaces)
        return "\(host):\(number.isEmpty ? "19132" : number)"
    }

    private func pick(_ server: String) {
        if let colon = server.lastIndex(of: ":"), Int(server[server.index(after: colon)...]) != nil {
            address = String(server[..<colon])
            port = String(server[server.index(after: colon)...])
        } else {
            address = server
            port = "19132"
        }
    }

    private var portValid: Bool {
        let number = port.trimmingCharacters(in: .whitespaces)
        return number.isEmpty || (Int(number).map { (1...65535).contains($0) } ?? false)
    }

    private var canSave: Bool {
        !address.trimmingCharacters(in: .whitespaces).isEmpty && portValid
            && !engine.customServers.contains { $0.lowercased() == target.lowercased() }
    }

    private var canConnect: Bool {
        !address.trimmingCharacters(in: .whitespaces).isEmpty && portValid && !engine.connecting
    }

    private func shortened(_ address: String) -> String {
        address.hasSuffix(":19132") ? String(address.dropLast(6)) : address
    }
}

struct ServerRow: View {
    var engine: SolarEngine
    let address: String
    let pick: () -> Void
    @State var hovering = false

    var body: some View {
        HStack(spacing: 12) {
            ZStack {
                RoundedRectangle(cornerRadius: 9).fill(Theme.accentDim).frame(width: 34, height: 34)
                Icon(.globe, color: Theme.accent).frame(width: 17, height: 17)
            }
            Text(address).font(.system(size: 15)).foregroundColor(Theme.primaryText)
            Spacer()
            if hovering {
                SecondaryButton(title: t("Remove"), compact: true, destructive: true) { engine.removeServer(address) }
                if !engine.status.running && engine.currentAccount != nil {
                    PrimaryButton(title: t("Connect"), compact: true) { engine.connect(to: address) }
                }
            } else {
                Icon(.chevron, color: Theme.secondaryText).frame(width: 14, height: 14)
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 11)
        .onHover { hovering = $0 }
        .onTapGesture(perform: pick)
    }
}
