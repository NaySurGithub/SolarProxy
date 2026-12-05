#pragma once

#include <initializer_list>
#include <string>
#include <vector>

#define SOLAR_TEXT(text) text

namespace solar::i18n {


struct Language {
    std::string code;
    std::string name;
};

const std::vector<Language> &languages();

std::string normalize(const std::string &code);

const std::string &translate(const std::string &language, const std::string &english);

std::string format(std::string pattern, std::initializer_list<std::string> arguments);

}
