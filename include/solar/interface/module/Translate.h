#pragma once

#include "solar/core/I18n.h"
#include "solar/interface/module/ModuleContext.h"

#include <initializer_list>
#include <string>

namespace solar {

inline std::string tr(const ModuleContext &context, const std::string &english) {
    return i18n::translate(context.language(), english);
}

inline std::string trf(const ModuleContext &context, const std::string &english,
                       std::initializer_list<std::string> arguments) {
    return i18n::format(i18n::translate(context.language(), english), arguments);
}

}
