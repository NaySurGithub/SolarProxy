#include "solar/core/ChatStyle.h"
#include "solar/interface/command/Command.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/form/MenuForm.h"
#include "solar/interface/module/ModuleForm.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solar {
namespace {

const std::string kTitle = "solar_click|";
const std::string kSettingsTitle = "solar_settings|";
constexpr std::array<ModuleCategory, 6> kCategories = {ModuleCategory::Combat, ModuleCategory::Movement,
                                                       ModuleCategory::Player, ModuleCategory::Visual,
                                                       ModuleCategory::World,  ModuleCategory::Misc};
constexpr std::array<const char *, 6> kCategoryNames = {SOLAR_TEXT("Combat"), SOLAR_TEXT("Movement"), SOLAR_TEXT("Player"),
                                                           SOLAR_TEXT("Visual"), SOLAR_TEXT("World"), SOLAR_TEXT("Misc")};
constexpr size_t kPreviousButton = kCategories.size();
constexpr size_t kNextButton = kPreviousButton + 1;
constexpr size_t kFirstTileButton = kNextButton + 1;
constexpr size_t kTilesPerPage = 12;
constexpr size_t kSearchButton = kFirstTileButton + 2 * kTilesPerPage;
constexpr size_t kQueryLength = 32;
constexpr size_t kNameWidth = 24;
constexpr size_t kDescriptionLength = 64;
const std::string kOn = "@1";
const std::string kOff = "@0";

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

std::string trimmed(const std::string &text) {
    const auto first = text.find_first_not_of(" \t");
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

std::string clip(std::string text, size_t length) {
    for (auto &character : text) {
        if (character == '\n') {
            character = ' ';
        }
    }
    if (text.size() > length) {
        size_t cut = length - 3;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        text.resize(cut);
        text += "...";
    }
    return text;
}

class ClickUi : public std::enable_shared_from_this<ClickUi> {
public:
    ClickUi(ModuleContext &session, ModuleHost &host, std::string prefix)
        : session_(session), host_(host), prefix_(std::move(prefix)) {
    }

    void show() {
        const auto modules = categoryModules();
        const size_t pages = std::max<size_t>(1, (modules.size() + kTilesPerPage - 1) / kTilesPerPage);
        page_ = std::min(page_, pages - 1);
        size_t enabled = 0;
        for (auto *module : host_.modules()) {
            enabled += host_.isEnabled(*module) ? 1 : 0;
        }

        MenuForm form(kTitle + (query_ ? trf(session_, "Search: {0}", {*query_})
                                       : tr(session_, kCategoryNames[category_])));
        form.body(trf(session_, "Page {0}/{1}  -  {2} enabled",
                      {std::to_string(page_ + 1), std::to_string(pages), std::to_string(enabled)}));
        for (size_t index = 0; index < kCategories.size(); ++index) {
            form.button((!query_ && index == category_ ? kOn : kOff) + kCategoryNames[index]);
        }
        form.button(page_ > 0 ? kOn + "<" : kOff + "<");
        form.button(page_ + 1 < pages ? kOn + ">" : kOff + ">");
        shown_.clear();
        for (size_t tile = 0; tile < kTilesPerPage; ++tile) {
            const size_t index = page_ * kTilesPerPage + tile;
            if (index >= modules.size()) {
                form.button("");
                form.button("");
                continue;
            }
            auto *module = modules[index];
            const auto reset = chat::code('r');
            std::string name = "!" + module->info().name.substr(0, kNameWidth - 1);
            name.resize(kNameWidth, '~');
            form.button((host_.isEnabled(*module) ? kOn : kOff) + name + reset +
                        clip(tr(session_, module->info().description), kDescriptionLength));
            form.button(module->settings().empty() ? "" : "@s");
            shown_.push_back(module->info().id);
        }
        form.button(query_ ? kOn + chat::code('f') + *query_ : kOff);
        session_.showMenu(form, [self = shared_from_this()](size_t button) { self->choose(button); });
    }

private:
    void search() {
        std::string title = kSettingsTitle + std::string("Search").append(kNameWidth - 6, '~') + "|[search]";
        for (size_t index = 0; index < shown_.size() && index < 8; ++index) {
            if (auto *entry = host_.find(shown_[index])) {
                title += "[" + std::to_string(index) + ":" + entry->info().name + "]";
                if (host_.isEnabled(*entry)) {
                    title += "[on:" + std::to_string(index) + "]";
                }
            }
        }
        CustomForm form(title);
        form.input(tr(session_, "Module name or description"), tr(session_, "e.g. aura"), query_.value_or(""));
        session_.showForm(form, [self = shared_from_this()](const json::Value *values) {
            if (values != nullptr && values->mType == json::Value::Type::Array && !values->mArray.empty() &&
                values->mArray.front()->isString()) {
                const auto query = trimmed(values->mArray.front()->mString).substr(0, kQueryLength);
                self->query_ = query.empty() ? std::nullopt : std::optional<std::string>(query);
                self->page_ = 0;
            }
            self->show();
        });
    }

    bool matches(Module &module) const {
        const auto query = lowered(*query_);
        const auto &info = module.info();
        const std::array<std::string, 4> texts = {info.name, info.description, tr(session_, info.name),
                                                  tr(session_, info.description)};
        for (const auto &text : texts) {
            if (lowered(text).find(query) != std::string::npos) {
                return true;
            }
        }
        return false;
    }

    std::vector<Module *> categoryModules() {
        std::vector<Module *> result;
        for (auto *module : host_.modules()) {
            if (query_ ? matches(*module) : module->info().category == kCategories[category_]) {
                result.push_back(module);
            }
        }
        std::sort(result.begin(), result.end(),
                  [](Module *left, Module *right) { return left->info().name < right->info().name; });
        return result;
    }

    void choose(size_t button) {
        if (button == kSearchButton) {
            search();
            return;
        }
        if (button < kCategories.size()) {
            category_ = button;
            query_.reset();
            page_ = 0;
        } else if (button == kPreviousButton) {
            page_ = page_ > 0 ? page_ - 1 : 0;
        } else if (button == kNextButton) {
            ++page_;
        } else {
            const size_t tile = (button - kFirstTileButton) / 2;
            if (tile >= shown_.size()) {
                return;
            }
            auto *module = host_.find(shown_[tile]);
            if (module == nullptr) {
                return;
            }
            if ((button - kFirstTileButton) % 2 == 1) {
                std::string editorTitle = module->info().name;
                editorTitle.resize(kNameWidth, '~');
                editorTitle = kSettingsTitle + editorTitle + "|";
                for (size_t index = 0; index < 8; ++index) {
                    auto *entry = index < shown_.size() ? host_.find(shown_[index]) : nullptr;
                    if (entry != nullptr) {
                        editorTitle += "[" + std::to_string(index) + ":" + entry->info().name + "]";
                        if (host_.isEnabled(*entry)) {
                            editorTitle += "[on:" + std::to_string(index) + "]";
                        }
                    }
                }
                showModuleForm(session_, host_, *module, prefix_, [self = shared_from_this()] { self->show(); },
                               editorTitle);
                return;
            }
            host_.setEnabled(*module, !host_.isEnabled(*module));
        }
        show();
    }

    ModuleContext &session_;
    ModuleHost &host_;
    std::string prefix_;
    size_t category_ = 0;
    size_t page_ = 0;
    std::optional<std::string> query_;
    std::vector<std::string> shown_;
};

class ClickUiCommand final : public Command {
public:
    ClickUiCommand() : Command({"gui", {"clickui", "click"}, "Opens the module menu", ""}) {
    }

    void execute(CommandContext &context) override {
        if (!context.session().showDduiClickUi()) {
            std::make_shared<ClickUi>(context.session(), context.modules(), context.prefix())->show();
        }
    }
};

SOLAR_COMMAND(ClickUiCommand);

}
}
