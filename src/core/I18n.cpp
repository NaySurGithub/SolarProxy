#include "solar/core/I18n.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace solar::i18n {
namespace {

using Catalog = std::unordered_map<std::string, std::string>;

#include "I18nCatalog.inc"

}

const std::vector<Language> &languages() {
    return kLanguages;
}

std::string normalize(const std::string &code) {
    std::string base;
    for (const char character : code) {
        if (character == '_' || character == '-') break;
        base += static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    const auto known = std::find_if(kLanguages.begin(), kLanguages.end(), [&base](const Language &language) {
        return language.code == base;
    });
    return known == kLanguages.end() ? "en" : base;
}

const std::string &translate(const std::string &language, const std::string &english) {
    const auto catalog = kCatalogs.find(language);
    if (catalog == kCatalogs.end()) return english;
    const auto entry = catalog->second.find(english);
    return entry == catalog->second.end() || entry->second.empty() ? english : entry->second;
}

std::string format(std::string pattern, std::initializer_list<std::string> arguments) {
    size_t index = 0;
    for (const auto &argument : arguments) {
        const std::string placeholder = "{" + std::to_string(index++) + "}";
        for (size_t at = pattern.find(placeholder); at != std::string::npos;
             at = pattern.find(placeholder, at + argument.size())) {
            pattern.replace(at, placeholder.size(), argument);
        }
    }
    return pattern;
}

}
