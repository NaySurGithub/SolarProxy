#include "solar/core/JsonWriter.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/module/ModuleRegistry.h"

#include <iostream>
#include <set>
#include <string>

int main(int argc, char **argv) {
    const bool usagesOnly = argc > 1 && std::string(argv[1]) == "usages";
    std::set<std::string> texts;
    std::set<std::string> usages;
    const auto add = [&texts](const std::string &text) {
        if (text.find_first_not_of(" \t\r\n") != std::string::npos) texts.insert(text);
    };
    for (const auto &descriptor : solar::ModuleRegistry::instance().modules()) {
        const auto module = descriptor.create();
        for (const auto &usage : module->usages()) usages.insert(usage);
        add(module->info().description);
        add(module->formIntro());
        for (const auto &usage : module->usages()) add(usage);
        for (const auto &action : module->formActions()) add(action.label);
        for (const auto &setting : module->settings()) {
            add(setting->label());
            add(setting->hint());
            add(setting->hintTitle());
            if (setting->type() == solar::SettingType::Choice) {
                for (const auto &option : setting->options()) add(option);
            }
        }
    }
    for (const auto &command : solar::CommandRegistry::instance().commands()) {
        add(command->info().description);
        add(command->info().usage);
        usages.insert(command->info().usage);
    }
    if (usagesOnly) texts = usages;
    std::cout << solar::json_writer::stringArray({texts.begin(), texts.end()}) << "\n";
}
