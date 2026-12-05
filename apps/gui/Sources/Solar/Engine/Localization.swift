import CSolarEngine
import Foundation

enum Localization {
    static var language = "en"
}

struct LanguageOption: Decodable {
    let code: String
    let name: String
}

func t(_ english: String, _ arguments: String...) -> String {
    var text = english
    if Localization.language != "en", let pointer = solar_translate(Localization.language, english) {
        text = String(cString: pointer)
        solar_string_free(pointer)
    }
    for (index, argument) in arguments.enumerated() {
        text = text.replacingOccurrences(of: "{\(index)}", with: argument)
    }
    return text
}
