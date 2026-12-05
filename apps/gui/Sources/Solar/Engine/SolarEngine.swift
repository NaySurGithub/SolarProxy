import CSolarEngine
import Foundation
import SwiftCrossUI

@MainActor
final class SolarEngine: SwiftCrossUI.ObservableObject {
    @SwiftCrossUI.Published var accounts: [Account] = []
    @SwiftCrossUI.Published var customServers: [String] = []
    @SwiftCrossUI.Published var recentServers: [String] = []
    @SwiftCrossUI.Published var modules: [Module] = []
    @SwiftCrossUI.Published var status = ProxyStatus.stopped
    @SwiftCrossUI.Published var deviceCode: DeviceCode?
    @SwiftCrossUI.Published var signingIn = false
    @SwiftCrossUI.Published var connecting = false
    @SwiftCrossUI.Published var log: [LogLine] = []
    @SwiftCrossUI.Published var lastError: String?
    @SwiftCrossUI.Published var language = "en"
    var languages: [LanguageOption] = []
    let version: String
    let dataDirectory: String

    private let handle: OpaquePointer
    private let worker = DispatchQueue(label: "solar.engine.worker")
    private var poller: Timer?

    init() throws {
        let data = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("SolarProxy", isDirectory: true)
        try FileManager.default.createDirectory(at: data, withIntermediateDirectories: true)
        dataDirectory = data.path

        var error: UnsafeMutablePointer<CChar>?
        #if canImport(Security)
            let created = solar_engine_create_with_credential_store(data.path, KeychainStore.callbacks(), &error)
        #else
            let created = solar_engine_create(data.path, &error)
        #endif
        guard let created else {
            throw EngineError(message: Self.take(error) ?? "The engine could not start")
        }
        handle = created
        version = Self.take(solar_version()) ?? ""
        let saved = UserDefaults.standard.string(forKey: "language")
        let system = Locale.preferredLanguages.first ?? "en"
        language = Self.take(solar_normalize_language(saved ?? system)) ?? "en"
        languages = Self.decodeStatic([LanguageOption].self, Self.take(solar_languages())) ?? []
        Localization.language = language
        _ = Self.take(solar_engine_set_language(handle, language))
        reload()
        poller = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.poll() }
        }
    }

    var currentAccount: Account? { accounts.first(where: \.current) }


    func signIn() {
        signingIn = true
        deviceCode = nil
        run(t("Microsoft sign-in")) { solar_engine_authenticate($0) } then: { [weak self] in
            self?.signingIn = false
            self?.deviceCode = nil
        }
    }

    func cancelSignIn() {
        solar_engine_cancel_authentication(handle)
    }

    func select(_ account: Account) {
        run(t("Switching account")) { solar_engine_select_account($0, account.id) }
    }

    func delete(_ account: Account) {
        run(t("Removing account")) { solar_engine_delete_account($0, account.id) }
    }


    func addServer(_ address: String) {
        let address = address.trimmingCharacters(in: .whitespaces)
        guard !address.isEmpty else { return }
        run(t("Saving server")) { solar_engine_add_custom_server($0, address) }
    }

    func removeServer(_ address: String) {
        run(t("Removing server")) { solar_engine_remove_custom_server($0, address) }
    }

    func clearRecent() {
        run(t("Clearing recent servers")) { solar_engine_clear_recent_servers($0) }
    }

    func connect(to address: String) {
        let address = address.trimmingCharacters(in: .whitespaces)
        guard !address.isEmpty, !status.running else { return }
        connecting = true
        append(t("Starting the proxy to {0}…", address))
        run(t("Connecting")) { engine in
            if let failure = solar_engine_start_server(engine, address) { return failure }
            return solar_engine_record_recent_server(engine, address)
        } then: { [weak self] in
            self?.connecting = false
        }
    }

    func stop() {
        worker.async { [handle] in solar_engine_stop(handle) }
        append(t("Proxy stopped"))
    }

    func runCommand(_ line: String) {
        guard !line.isEmpty else { return }
        append("› \(line)")
        run(t("Command")) { solar_engine_run_chat_line($0, line) }
    }


    func setModule(_ module: Module, enabled: Bool) {
        if let index = modules.firstIndex(where: { $0.id == module.id }) {
            modules[index].enabled = enabled
        }
        run(module.name) { solar_engine_set_module_enabled($0, module.id, enabled ? 1 : 0) }
    }

    func settings(for module: Module) -> [ModuleSetting] {
        decode([ModuleSetting].self, Self.take(solar_engine_module_settings(handle, module.id))) ?? []
    }

    func setSetting(_ module: Module, key: String, value: String) {
        run("\(module.name) · \(key)") { solar_engine_set_module_setting($0, module.id, key, value) }
    }

    func setLanguage(_ code: String) {
        UserDefaults.standard.set(code, forKey: "language")
        Localization.language = code
        language = code
        run(t("Language")) { solar_engine_set_language($0, code) }
    }


    private func run(
        _ label: String,
        _ call: @escaping (OpaquePointer) -> UnsafeMutablePointer<CChar>?,
        then done: (() -> Void)? = nil
    ) {
        worker.async { [weak self, handle] in
            let failure = Self.take(call(handle))
            DispatchQueue.main.async {
                guard let self else { return }
                if let failure, !failure.isEmpty {
                    self.append("\(label): \(failure)", isError: true)
                    self.lastError = failure
                }
                done?()
                self.reload()
            }
        }
    }

    private func reload() {
        accounts = decode([Account].self, Self.take(solar_engine_accounts(handle))) ?? []
        customServers = decode([String].self, Self.take(solar_engine_custom_servers(handle))) ?? []
        recentServers = decode([String].self, Self.take(solar_engine_recent_servers(handle))) ?? []
        modules = decode([Module].self, Self.take(solar_engine_modules(handle))) ?? []
    }

    private func poll() {
        while let text = Self.take(solar_engine_next_event(handle)), !text.isEmpty {
            guard let event = decode(EngineEvent.self, text) else { continue }
            switch event.kind {
                case "deviceCode":
                    deviceCode = decode(DeviceCode.self, event.value)
                case "gamertag":
                    append(t("Signed in as {0}", event.value))
                case "authenticated":
                    reload()
                case "sessionError":
                    append(t("Session error: {0}", event.value), isError: true)
                default:
                    append("\(event.kind) : \(event.value)")
            }
        }
        if let next = decode(ProxyStatus.self, Self.take(solar_engine_proxy_status(handle))), next != status {
            if next.connected && !status.connected { append(t("Minecraft joined through {0}", next.local)) }
            status = next
        }
    }

    private func append(_ text: String, isError: Bool = false) {
        log.append(LogLine(text: text, isError: isError))
        if log.count > 500 { log.removeFirst(log.count - 500) }
    }

    private static func decodeStatic<T: Decodable>(_ type: T.Type, _ text: String?) -> T? {
        guard let text, let data = text.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode(type, from: data)
    }

    private func decode<T: Decodable>(_ type: T.Type, _ text: String?) -> T? {
        guard let text, let data = text.data(using: .utf8) else { return nil }
        return try? JSONDecoder().decode(type, from: data)
    }

    nonisolated private static func take(_ pointer: UnsafeMutablePointer<CChar>?) -> String? {
        guard let pointer else { return nil }
        defer { solar_string_free(pointer) }
        return String(cString: pointer)
    }
}

struct EngineError: Error {
    let message: String
}

struct LogLine: Identifiable {
    let id = UUID()
    let date = Date()
    let text: String
    let isError: Bool
}
