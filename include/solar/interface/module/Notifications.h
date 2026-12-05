#pragma once

#include <string>

namespace solar {

class ModuleContext;

void notify(ModuleContext &context, const std::string &title, const std::string &text);

}
