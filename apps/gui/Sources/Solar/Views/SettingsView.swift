import Foundation
import SwiftCrossUI

struct SettingsView: View {
    var engine: SolarEngine

    var body: some View {
        Screen {
            ScreenHeader(title: t("Settings"))

            SectionBlock(title: t("Language")) {
                GroupedCard {
                    ForEach(Array(engine.languages.enumerated()), id: \.element.code) { index, language in
                        if index > 0 { RowDivider() }
                        LanguageRow(name: language.name, selected: engine.language == language.code) {
                            engine.setLanguage(language.code)
                        }
                    }
                }
            }

            SectionBlock(title: t("About")) {
                GroupedCard {
                    SettingsRow(label: t("Version")) {
                        Text(engine.version).font(.system(size: 14)).foregroundColor(Theme.secondaryText)
                    }
                    RowDivider()
                    SettingsRow(label: t("Data")) {
                        Text(engine.dataDirectory).font(.system(size: 12)).foregroundColor(Theme.secondaryText)
                    }
                }
            }
        }
    }
}

struct LanguageRow: View {
    let name: String
    let selected: Bool
    let action: () -> Void
    @State var hovering = false

    var body: some View {
        SettingsRow(label: name) {
            if selected {
                StatusDot(color: Theme.accent)
            }
        }
        .background(Rectangle().fill(hovering ? Theme.surfaceRaised : Theme.surface))
        .onHover { hovering = $0 }
        .onTapGesture(perform: action)
    }
}

struct LogView: View {
    var engine: SolarEngine
    @State var command = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 20) {
            ScreenHeader(title: t("Log"), subtitle: t("What the proxy is doing, and a line for its commands."))

            ScrollView {
                VStack(alignment: .leading, spacing: 6) {
                    if engine.log.isEmpty {
                        Text(t("Nothing yet. Start the proxy from Play.")).font(.system(size: 13))
                            .foregroundColor(Theme.secondaryText)
                    }
                    ForEach(engine.log) { line in
                        HStack(alignment: .top, spacing: 12) {
                            Text(Self.time.string(from: line.date))
                                .font(.system(size: 12).monospaced())
                                .foregroundColor(Theme.secondaryText)
                            Text(line.text)
                                .font(.system(size: 12).monospaced())
                                .foregroundColor(line.isError ? Theme.offline : Theme.primaryText)
                            Spacer()
                        }
                    }
                }
                .padding(16)
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(RoundedRectangle(cornerRadius: 16).fill(Theme.surface))
            .overlay { RoundedRectangle(cornerRadius: 16).stroke(Theme.stroke, style: StrokeStyle(width: 1)) }

            HStack(spacing: 10) {
                InputField(icon: .chevron, placeholder: t("Command, e.g. .help"), text: $command)
                    .onSubmit(perform: send)
                PrimaryButton(title: t("Send"), enabled: !command.isEmpty, compact: true, action: send)
            }
        }
        .padding(.horizontal, 40)
        .padding(.top, 34)
        .padding(.bottom, 28)
    }

    private func send() {
        engine.runCommand(command)
        command = ""
    }

    private static let time: DateFormatter = {
        let formatter = DateFormatter()
        formatter.dateFormat = "HH:mm:ss"
        return formatter
    }()
}
