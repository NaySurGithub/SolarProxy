#include "solar/core/ChatStyle.h"
#include "solar/game/render/ItemGlyphs.h"
#include "solar/game/render/Shape.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/game/world/World.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/ModuleRegistry.h"
#include "solar/interface/module/Translate.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace solar {
namespace {

constexpr float kNameHeight = 1.1f;
constexpr float kNameScale = 1.8f;
constexpr size_t kItemsLength = 512;
constexpr float kGlyphHeight = 0.2f;
constexpr float kGlyphScale = 2.4f;
constexpr size_t kPickerLimit = 60;
const uint32_t kGlyphColor = argb(255, 255, 255);
const uint32_t kNameColor = argb(220, 255, 255);
const uint32_t kTransparent = argb(0, 0, 0, 0);
const std::string kNamespace = "minecraft:";

std::string normalize(std::string term) {
    std::transform(term.begin(), term.end(), term.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    std::istringstream words(term);
    std::string word;
    std::string joined;
    while (words >> word) {
        joined += (joined.empty() ? "" : "_") + word;
    }
    if (joined.rfind(kNamespace, 0) == 0) {
        joined = joined.substr(kNamespace.size());
    }
    return joined;
}

std::vector<std::string> parseItems(const std::string &list) {
    std::vector<std::string> terms;
    std::set<std::string> seen;
    std::istringstream stream(list);
    std::string raw;
    while (std::getline(stream, raw, ',')) {
        const auto term = normalize(raw);
        if (!term.empty() && seen.insert(term).second) {
            terms.push_back(term);
        }
    }
    return terms;
}

std::string joinItems(const std::vector<std::string> &terms) {
    std::string joined;
    for (const auto &term : terms) {
        joined += (joined.empty() ? "" : ", ") + term;
    }
    return joined;
}

std::string listText(const ModuleContext &context, const std::vector<std::string> &terms) {
    if (terms.empty()) {
        return tr(context, "nothing");
    }
    auto text = joinItems(terms);
    std::replace(text.begin(), text.end(), '_', ' ');
    return text;
}

std::string humanize(const std::string &name) {
    std::string text = name.substr(name.find(':') == std::string::npos ? 0 : name.find(':') + 1);
    bool start = true;
    for (auto &character : text) {
        if (character == '_') {
            character = ' ';
            start = true;
        } else if (start) {
            character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
            start = false;
        }
    }
    return text;
}

class ItemEsp final : public Module {
public:
    ItemEsp()
        : Module({"item_esp", "ItemESP", ModuleCategory::Visual,
                  "Shows nearby dropped items through walls with their name.", false, {"items"}}),
          range_(integer("range", "Range", 32, 8, 128)), limit_(integer("limit", "Limit", 16, 1, 64)),
          showNames_(toggle("show_names", "Show names", true)),
          showGlyphs_(toggle("show_glyphs", "Show icons", true)), allItems_(toggle("all_items", "All items", true)),
          items_(text("items", "Selected items", "", kItemsLength)) {
        setUsages({"add <items...>", "remove <items...>", "list", "all", "selected", "search <name...>"});
        setForm(chat::gray() + "ItemESP draws the dropped items around you through walls.\n" + chat::code('6') +
                    "Range" + chat::gray() + " is how far to look, " + chat::code('6') + "Limit" + chat::gray() +
                    " how many of the closest to draw.\n" + chat::code('6') + "Selected items" + chat::gray() +
                    " takes names or parts of names, like " + chat::code('6') + "elytra, netherite" + chat::gray() +
                    ".\n" + chat::gray() + "Use " + chat::code('6') + ".itemesp search <name>" + chat::gray() +
                    " to pick items from a list.\n" + chat::gray() + "Icons need the Solar pack to be loaded.",
                false);
    }

    void onDraw(ModuleContext &context, ShapeCanvas &canvas) override {
        if (!showNames_.value() && !showGlyphs_.value()) {
            return;
        }
        const auto origin = context.world().player().position;
        const float limit = static_cast<float>(range_.value()) * static_cast<float>(range_.value());
        const auto terms = parseItems(items_.value());
        std::vector<std::pair<float, const Entity *>> candidates;
        for (const auto &[runtimeId, entity] : context.world().entities()) {
            if (entity.kind != EntityKind::Item || entity.uniqueId == 0 || entity.itemName.empty() ||
                (!allItems_.value() && !matches(entity.itemName, terms))) {
                continue;
            }
            const float x = entity.position.x - origin.x;
            const float y = entity.position.y - origin.y;
            const float z = entity.position.z - origin.z;
            const float distance = x * x + y * y + z * z;
            if (distance <= limit) {
                candidates.emplace_back(distance, &entity);
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto &left, const auto &right) {
            return left.first < right.first;
        });
        if (candidates.size() > static_cast<size_t>(limit_.value())) {
            candidates.resize(static_cast<size_t>(limit_.value()));
        }
        for (const auto &[distance, entity] : candidates) {
            const auto id = std::to_string(entity->uniqueId);
            if (showGlyphs_.value()) {
                attach(canvas.text("itemesp_glyph:" + id, {0.0f, kGlyphHeight, 0.0f}, itemGlyph(entity->itemName),
                                   kGlyphColor),
                       entity->uniqueId, kGlyphScale);
            }
            if (showNames_.value()) {
                std::string label = humanize(entity->itemName);
                if (entity->itemCount > 1) {
                    label += " (x" + std::to_string(entity->itemCount) + ")";
                }
                attach(canvas.text("itemesp_name:" + id, {0.0f, kNameHeight, 0.0f}, label, kNameColor),
                       entity->uniqueId, kNameScale);
            }
        }
    }

    bool onCommand(ModuleContext &context, const std::vector<std::string> &arguments) override {
        const auto &action = arguments.front();
        std::string rest;
        for (size_t index = 1; index < arguments.size(); ++index) {
            rest += (rest.empty() ? "" : " ") + arguments[index];
        }
        auto *host = context.moduleHost();
        if (host == nullptr) {
            return false;
        }
        if (action == "add") {
            auto terms = parseItems(items_.value());
            for (const auto &term : parseItems(rest)) {
                if (std::find(terms.begin(), terms.end(), term) == terms.end()) {
                    terms.push_back(term);
                }
            }
            host->setSetting(*this, items_, joinItems(terms));
            host->setSetting(*this, allItems_, "off");
            context.message(chat::green() + tr(context, "ItemESP now shows:") + " " + chat::code('6') +
                            listText(context, terms));
            return true;
        }
        if (action == "remove") {
            const auto removed = parseItems(rest);
            std::vector<std::string> kept;
            for (const auto &term : parseItems(items_.value())) {
                if (std::find(removed.begin(), removed.end(), term) == removed.end()) {
                    kept.push_back(term);
                }
            }
            host->setSetting(*this, items_, joinItems(kept));
            context.message(chat::green() + tr(context, "ItemESP now shows:") + " " + chat::code('6') +
                            listText(context, kept));
            return true;
        }
        if (action == "list") {
            if (allItems_.value()) {
                context.message(chat::green() + trf(context, "ItemESP shows {0}.",
                                                    {chat::code('6') + tr(context, "all items") + chat::green()}));
            } else {
                context.message(chat::green() + tr(context, "ItemESP shows:") + " " + chat::code('6') +
                                listText(context, parseItems(items_.value())));
            }
            return true;
        }
        if (action == "all") {
            host->setSetting(*this, allItems_, "on");
            context.message(chat::green() + trf(context, "ItemESP shows {0}.",
                                                {chat::code('6') + tr(context, "all items") + chat::green()}));
            return true;
        }
        if (action == "search") {
            openPicker(context, rest);
            return true;
        }
        if (action == "selected") {
            host->setSetting(*this, allItems_, "off");
            context.message(chat::green() + tr(context, "ItemESP shows:") + " " + chat::code('6') +
                            listText(context, parseItems(items_.value())));
            return true;
        }
        return false;
    }

private:
    static void attach(Shape &shape, int64_t uniqueId, float scale) {
        shape.attachedTo = uniqueId;
        shape.scale = scale;
        shape.background = kTransparent;
    }

    void openPicker(ModuleContext &context, const std::string &query) {
        const auto wanted = normalize(query);
        std::vector<std::string> names;
        for (const auto &name : context.itemNames()) {
            const auto shortName = normalize(name);
            if (wanted.empty() || shortName.find(wanted) != std::string::npos) {
                names.push_back(shortName);
            }
        }
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        if (names.size() > kPickerLimit) {
            names.resize(kPickerLimit);
        }
        if (names.empty()) {
            context.message(chat::red() +
                            trf(context, "No item matches {0}.", {chat::code('6') + query + chat::red()}));
            return;
        }
        const auto selected = parseItems(items_.value());
        CustomForm form(tr(context, "ItemESP items"));
        form.label(chat::gray() + trf(context, "Check the items ItemESP should show. Results for {0}.",
                                            {chat::code('6') + query + chat::gray()}));
        for (const auto &name : names) {
            auto text = name;
            std::replace(text.begin(), text.end(), '_', ' ');
            form.toggle(text, std::find(selected.begin(), selected.end(), name) != selected.end());
        }
        context.showForm(form, [this, &context, names](const json::Value *values) {
            if (values == nullptr || !values->isArray() || values->mArray.size() != names.size() + 1) {
                return;
            }
            std::vector<std::string> terms;
            for (const auto &term : parseItems(items_.value())) {
                if (std::find(names.begin(), names.end(), term) == names.end()) {
                    terms.push_back(term);
                }
            }
            for (size_t index = 0; index < names.size(); ++index) {
                if (values->mArray[index + 1]->boolean()) {
                    terms.push_back(names[index]);
                }
            }
            if (auto *host = context.moduleHost()) {
                host->setSetting(*this, items_, joinItems(terms));
                host->setSetting(*this, allItems_, "off");
            }
            context.message(chat::green() + tr(context, "ItemESP now shows:") + " " + chat::code('6') +
                            listText(context, terms));
        });
    }

    static bool matches(const std::string &name, const std::vector<std::string> &terms) {
        const auto normalized = normalize(name);
        return std::any_of(terms.begin(), terms.end(), [&normalized](const std::string &term) {
            return normalized.find(term) != std::string::npos;
        });
    }

    IntegerSetting &range_;
    IntegerSetting &limit_;
    ToggleSetting &showNames_;
    ToggleSetting &showGlyphs_;
    ToggleSetting &allItems_;
    TextSetting &items_;
};

SOLAR_MODULE(ItemEsp);

}
}
