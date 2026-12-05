#pragma once

#include "solar/interface/module/ModuleHost.h"

#include <functional>
#include <string>

namespace solar {

void showModuleForm(ModuleContext &context, ModuleHost &host, Module &module, const std::string &commandPrefix,
                    std::function<void()> onClosed = {}, const std::string &title = {});

}
