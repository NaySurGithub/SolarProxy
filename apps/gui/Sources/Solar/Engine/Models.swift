import Foundation

struct Account: Decodable, Identifiable {
    let id: String
    let name: String?
    let xuid: String?
    let current: Bool
    let avatarUrl: String?

    var displayName: String { name ?? id }
}

struct ProxyStatus: Decodable, Equatable {
    let running: Bool
    let connected: Bool
    let local: String
    let remote: String

    static let stopped = ProxyStatus(running: false, connected: false, local: "", remote: "")
}

struct Module: Decodable, Identifiable {
    let id: String
    let name: String
    var enabled: Bool
    let category: String
    let description: String
}

struct ModuleSetting: Decodable, Identifiable {
    let key: String
    let name: String
    let type: String
    let value: String
    let min: Double
    let max: Double
    let options: [String]
    let optionLabels: [String]
    let hidden: Bool

    var id: String { key }

    private enum CodingKeys: String, CodingKey {
        case key, name, type, value, min, max, options, optionLabels, hidden
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        key = try container.decode(String.self, forKey: .key)
        name = try container.decode(String.self, forKey: .name)
        type = try container.decode(String.self, forKey: .type)
        if let flag = try? container.decode(Bool.self, forKey: .value) {
            value = flag ? "on" : "off"
        } else if let number = try? container.decode(Double.self, forKey: .value) {
            value = number.rounded() == number ? String(Int(number)) : String(number)
        } else {
            value = (try? container.decode(String.self, forKey: .value)) ?? ""
        }
        min = (try? container.decode(Double.self, forKey: .min)) ?? 0
        max = (try? container.decode(Double.self, forKey: .max)) ?? 0
        options = (try? container.decode([String].self, forKey: .options)) ?? []
        optionLabels = (try? container.decode([String].self, forKey: .optionLabels)) ?? []
        hidden = (try? container.decode(Bool.self, forKey: .hidden)) ?? false
    }
}

struct DeviceCode: Decodable {
    let verificationURI: String
    let userCode: String

    private enum CodingKeys: String, CodingKey {
        case verificationURI = "verification_uri"
        case userCode = "user_code"
    }
}

struct EngineEvent: Decodable {
    let kind: String
    let value: String

    private enum CodingKeys: String, CodingKey {
        case kind = "Kind"
        case value = "Value"
    }

    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        kind = try container.decode(String.self, forKey: .kind)
        if let flag = try? container.decode(Bool.self, forKey: .value) {
            value = flag ? "true" : "false"
        } else {
            value = try container.decode(String.self, forKey: .value)
        }
    }
}
