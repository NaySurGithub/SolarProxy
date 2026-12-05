import SwiftCrossUI

struct ModulesView: View {
    var engine: SolarEngine
    @State var search = ""
    @State var selected: String?

    var body: some View {
        if let id = selected, let module = engine.modules.first(where: { $0.id == id }) {
            ModuleDetailView(engine: engine, module: module) { selected = nil }
        } else {
            list
        }
    }

    private var list: some View {
        Screen {
            ScreenHeader(title: t("Modules"), subtitle: t("Changes apply the next time you connect."))

            if engine.modules.isEmpty {
                EmptyCard(
                    icon: .modules,
                    title: t("No modules yet"),
                    message: t("Start the proxy once so Solar can create your module list.")
                )
            } else {
                InputField(icon: .search, placeholder: t("Search modules"), text: $search, fill: Theme.surface)

                SectionBlock(title: "\(t("Enabled")) · \(engine.modules.filter(\.enabled).count)") {
                    GroupedCard {
                        ForEach(Array(filtered.enumerated()), id: \.element.id) { index, module in
                            if index > 0 { RowDivider() }
                            ModuleRow(engine: engine, module: module) { selected = module.id }
                        }
                    }
                }
            }
        }
    }

    private var filtered: [Module] {
        let query = search.trimmingCharacters(in: .whitespaces).lowercased()
        guard !query.isEmpty else { return engine.modules }
        return engine.modules.filter { $0.name.lowercased().contains(query) }
    }
}

struct ModuleRow: View {
    var engine: SolarEngine
    let module: Module
    let open: () -> Void
    @State var hovering = false

    var body: some View {
        HStack(spacing: 12) {
            VStack(alignment: .leading, spacing: 2) {
                Text(module.name).font(.system(size: 15)).foregroundColor(Theme.primaryText)
                if hovering && !module.description.isEmpty {
                    Text(module.description).font(.system(size: 12)).foregroundColor(Theme.secondaryText)
                }
            }
            Spacer()
            Icon(.chevron, color: hovering ? Theme.primaryText : Theme.secondaryText)
                .frame(width: 14, height: 14)
                .onTapGesture(perform: open)
            Toggle("", isOn: Binding(get: { module.enabled }, set: { engine.setModule(module, enabled: $0) }))
                .toggleStyle(.switch)
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 13)
        .onHover { hovering = $0 }
    }
}

struct ModuleDetailView: View {
    var engine: SolarEngine
    let module: Module
    let back: () -> Void

    var body: some View {
        let settings = engine.settings(for: module).filter { !$0.hidden }
        return Screen {
            HStack(spacing: 12) {
                ZStack {
                    Circle().fill(Theme.surfaceRaised).frame(width: 34, height: 34)
                    Icon(.back, color: Theme.primaryText).frame(width: 14, height: 14)
                }
                .onTapGesture(perform: back)
                Spacer()
            }

            ScreenHeader(title: module.name, subtitle: module.description.isEmpty ? nil : module.description)

            SectionBlock(title: t("Enabled")) {
                GroupedCard {
                    SettingsRow(label: module.name) {
                        Toggle("", isOn: Binding(get: { module.enabled }, set: { engine.setModule(module, enabled: $0) }))
                            .toggleStyle(.switch)
                    }
                }
            }

            if settings.isEmpty {
                Card {
                    VStack(alignment: .leading, spacing: 6) {
                        Text(t("No settings")).font(.system(size: 15, weight: .semibold)).foregroundColor(Theme.primaryText)
                        Text(t("This module has nothing to configure."))
                            .font(.system(size: 13))
                            .foregroundColor(Theme.secondaryText)
                    }
                }
            } else {
                SectionBlock(title: t("Settings")) {
                    GroupedCard {
                        ForEach(Array(settings.enumerated()), id: \.element.id) { index, setting in
                            if index > 0 { RowDivider() }
                            SettingField(engine: engine, module: module, setting: setting)
                        }
                    }
                }
            }
        }
    }
}

struct SettingField: View {
    var engine: SolarEngine
    let module: Module
    let setting: ModuleSetting
    @State var draft: String?

    var body: some View {
        SettingsRow(label: setting.name, detail: range) {
            switch setting.type {
                case "bool":
                    Toggle(
                        "",
                        isOn: Binding(
                            get: { setting.value == "on" },
                            set: { engine.setSetting(module, key: setting.key, value: $0 ? "on" : "off") }
                        )
                    )
                    .toggleStyle(.switch)
                case "enum":
                    HStack(spacing: 6) {
                        ForEach(Array(setting.options.enumerated()), id: \.offset) { index, option in
                            Pill(title: label(index), selected: option == setting.value) {
                                engine.setSetting(module, key: setting.key, value: option)
                            }
                        }
                    }
                default:
                    HStack(spacing: 8) {
                        TextField(setting.value, text: Binding(get: { draft ?? setting.value }, set: { draft = $0 }))
                            .font(.system(size: 14))
                            .frame(width: 150)
                            .padding(.horizontal, 10)
                            .padding(.vertical, 6)
                            .background(RoundedRectangle(cornerRadius: 9).fill(Theme.surfaceRaised))
                        if let draft, draft != setting.value {
                            PrimaryButton(title: t("Save"), compact: true) {
                                engine.setSetting(module, key: setting.key, value: draft)
                                self.draft = nil
                            }
                        }
                    }
            }
        }
    }

    private var range: String? {
        guard setting.type == "int" || setting.type == "float", setting.max > setting.min else { return nil }
        return "\(Int(setting.min)) – \(Int(setting.max))"
    }

    private func label(_ index: Int) -> String {
        index < setting.optionLabels.count ? setting.optionLabels[index] : setting.options[index]
    }
}
