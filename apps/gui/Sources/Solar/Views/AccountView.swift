import Foundation
import SwiftCrossUI

struct AccountView: View {
    var engine: SolarEngine

    var body: some View {
        Screen {
            ScreenHeader(title: t("Account"))

            if let code = engine.deviceCode {
                SectionBlock(title: t("Microsoft sign-in")) { DeviceCodeCard(engine: engine, code: code) }
            } else if engine.signingIn {
                Card {
                    HStack(spacing: 12) {
                        ProgressView()
                        Text(t("Waiting for Microsoft…")).font(.system(size: 14)).foregroundColor(Theme.secondaryText)
                        Spacer()
                    }
                }
            }

            if engine.accounts.isEmpty {
                EmptyCard(
                    icon: .user,
                    title: t("No account connected"),
                    message: t("Sign in with Microsoft to start playing.")
                )
            } else {
                SectionBlock(title: t("Minecraft accounts")) {
                    VStack(spacing: 10) {
                        ForEach(engine.accounts) { account in
                            AccountRow(engine: engine, account: account)
                        }
                    }
                }
            }

            if !engine.signingIn {
                PrimaryButton(title: t("Add account")) { engine.signIn() }
            }
        }
    }
}

struct AccountRow: View {
    var engine: SolarEngine
    let account: Account

    var body: some View {
        Card(padding: 14) {
            HStack(spacing: 12) {
                ZStack {
                    Circle().fill(Theme.accentDim).frame(width: 40, height: 40)
                    Text(String(account.displayName.prefix(1)).uppercased())
                        .font(.system(size: 16, weight: .bold))
                        .foregroundColor(Theme.accent)
                }
                VStack(alignment: .leading, spacing: 3) {
                    Text(account.displayName).font(.system(size: 15, weight: .semibold)).foregroundColor(Theme.primaryText)
                    if account.current {
                        HStack(spacing: 6) {
                            StatusDot(color: Theme.online)
                            Text(t("Active")).font(.system(size: 12)).foregroundColor(Theme.online)
                        }
                    }
                }
                Spacer()
                if !account.current {
                    SecondaryButton(title: t("Use"), compact: true) { engine.select(account) }
                }
                SecondaryButton(title: t("Remove"), compact: true, destructive: true) { engine.delete(account) }
            }
        }
    }
}

struct DeviceCodeCard: View {
    var engine: SolarEngine
    let code: DeviceCode

    var body: some View {
        Card {
            VStack(alignment: .leading, spacing: 14) {
                Text(t("Open {0} and enter this code:", code.verificationURI))
                    .font(.system(size: 13))
                    .foregroundColor(Theme.secondaryText)
                Text(code.userCode)
                    .font(.system(size: 34, weight: .bold).monospaced())
                    .foregroundColor(Theme.primaryText)
                    .padding(.vertical, 12)
                    .frame(maxWidth: .infinity)
                    .background(RoundedRectangle(cornerRadius: 12).fill(Theme.surfaceRaised))
                PrimaryButton(title: t("Open Microsoft")) { openURL(code.verificationURI) }
                SecondaryButton(title: t("Cancel")) { engine.cancelSignIn() }
            }
        }
    }
}

func openURL(_ url: String) {
    let process = Process()
    #if os(macOS)
        process.executableURL = URL(fileURLWithPath: "/usr/bin/open")
        process.arguments = [url]
    #elseif os(Windows)
        process.executableURL = URL(fileURLWithPath: "C:\\Windows\\System32\\rundll32.exe")
        process.arguments = ["url.dll,FileProtocolHandler", url]
    #else
        process.executableURL = URL(fileURLWithPath: "/usr/bin/xdg-open")
        process.arguments = [url]
    #endif
    try? process.run()
}
