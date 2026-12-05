#include "solar/core/JsonWriter.h"
#include "solar/interface/module/ModuleForm.h"
#include "solar/mobile/engine/ModuleStore.h"

#include "../pathfinding/Fixture.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"

#include <iostream>

namespace {

using pathfind_test::require;

class Context final : public pathfind_test::Context {
public:
    void sendToServer(const Packet &packet) override {
        if (packet.getId() == MinecraftPacketIds::InventoryTransaction) {
            uses.push_back(static_cast<const InventoryTransactionPacket &>(packet));
        } else if (packet.getId() == MinecraftPacketIds::ItemStackRequest) {
            ++transfers;
        }
    }

    std::vector<InventoryTransactionPacket> uses;
    int transfers = 0;
};

struct Fixture {
    Context context;
    std::shared_ptr<solar::ModuleConfig> config = std::make_shared<solar::ModuleConfig>();
    solar::ModuleHost host{context, config, context.logger()};
    solar::mobile::ModuleStore store{config};
    solar::Module *module = host.find("auto_soup");

    Fixture() {
        require(module != nullptr, "AutoSoup did not register");
        context.host(&host);
        UpdateAttributesPacket health;
        health.mRuntimeActorId = 1;
        AttributeData attribute;
        attribute.mName = "minecraft:health";
        attribute.mMaximum = 20;
        attribute.mValue = 10;
        health.mAttributes.push_back(attribute);
        context.worldPacket(health);
        store.setSetting("auto_soup", "switch_delay", "0");
    }

    ~Fixture() {
        host.shutdown();
        context.host(nullptr);
    }

    void item(int slot, const char *name, int count = 1) {
        ItemStack stack;
        stack.mDefinition = std::make_shared<ItemDefinition>(name, 1, false, Tag{});
        stack.mCount = count;
        stack.mUsingNetId = true;
        stack.mNetId = slot + 10;
        context.inventory().assume({solar::ContainerKind::Inventory, slot}, stack);
    }

    void clear(int slot) {
        context.inventory().assume({solar::ContainerKind::Inventory, slot}, ItemStack::air());
    }

    solar::SettingBase &selection() {
        return *module->findSetting("soup_item");
    }

    void use() {
        host.setEnabled(*module, true);
        host.tick();
        host.tick();
    }
};

void inventoryChoicesAndSchema() {
    Fixture fixture;
    fixture.item(0, "minecraft:mushroom_stew");
    fixture.item(1, "minecraft:apple");
    fixture.item(2, "minecraft:apple");
    fixture.item(3, "minecraft:diamond", 0);
    fixture.item(9, "minecraft:stick");
    fixture.host.tick();
    const std::vector<std::string> expected{"Automatic", "minecraft:apple", "minecraft:mushroom_stew",
                                            "minecraft:stick"};
    require(fixture.selection().options() == expected, "Selector must list all nonempty inventory types once");
    require(!fixture.host.isEnabled(*fixture.module), "Inventory choices must refresh while AutoSoup is disabled");
    const auto settings = json::parse(fixture.store.settingsJson("auto_soup"));
    require(settings && settings->isArray(), "Mobile setting schema is invalid");
    const json::Value *picker = nullptr;
    for (const auto &setting : settings->mArray) {
        if (setting->get("key")->string() == "soup_item") {
            picker = setting.get();
        }
    }
    require(picker && picker->get("type")->string() == "enum" && picker->get("control")->string() == "step_slider" &&
                picker->get("options")->mArray.size() == 4 &&
                picker->get("optionLabels")->mArray[1]->string() == "Apple",
            "Desktop schema must expose live inventory choices and readable slider labels");
}

void customSelectionAndRefill() {
    Fixture fixture;
    fixture.item(0, "minecraft:mushroom_stew");
    fixture.item(9, "minecraft:apple");
    fixture.store.setSetting("auto_soup", "soup_item", "\"minecraft:apple\"");
    fixture.use();
    require(fixture.context.transfers == 1 && fixture.context.uses.size() == 1 &&
                solar::itemIdentifier(fixture.context.uses.front().mItemInHand) == "minecraft:apple",
            "Selected item must be refilled and used instead of another stew");
    require(solar::itemIdentifier(fixture.context.inventory().item({solar::ContainerKind::Inventory, 0})) ==
                "minecraft:mushroom_stew",
            "Selecting a custom item must leave other soups alone");
}

void missingSelectionAndRestore() {
    Fixture fixture;
    fixture.store.setSetting("auto_soup", "soup_item", "\"minecraft:apple\"");
    fixture.item(0, "minecraft:mushroom_stew");
    fixture.use();
    require(fixture.context.uses.empty(), "Missing custom item must not fall back to a different food");
    auto restored = solar::ModuleRegistry::instance().find("auto_soup")->create();
    const auto saved = json::parse(*fixture.config->setting("auto_soup", "soup_item"));
    require(restored->findSetting("soup_item")->assignJson(*saved) &&
                restored->findSetting("soup_item")->valueText() == "minecraft:apple",
            "Saved selection must survive a new module before inventory arrives");
}

void stableFormSnapshot() {
    Fixture fixture;
    fixture.item(1, "minecraft:apple");
    fixture.item(9, "minecraft:stick");
    solar::showModuleForm(fixture.context, fixture.host, *fixture.module, ".");
    const auto form = json::parse(fixture.context.lastForm);
    require(form && form->get("content") && form->get("content")->mArray.size() > 3,
            "Settings form content is missing: " + fixture.context.lastForm);
    const auto &control = form->get("content")->mArray[3];
    require(control && control->get("type"), "Soup control is missing: " + fixture.context.lastForm);
    require(control->get("steps"), "Soup item slider is missing: " + fixture.context.lastForm);
    require(control->get("type")->string() == "step_slider" && control->get("steps")->mArray[1]->string() == "Apple",
            "In-game settings must contain the inventory step slider");
    fixture.item(1, "minecraft:bread");
    fixture.host.tick();
    require(fixture.selection().options()[1] == "minecraft:bread", "Fixture inventory did not change");
    const auto answer = json::parse("[null,false,6,1,0,150,true,true]");
    fixture.context.formResponse(answer.get());
    require(fixture.selection().valueText() == "minecraft:apple",
            "Open form indices must resolve against the displayed inventory snapshot");
}

void formTextEscaping() {
    std::string text = "Line one\nLine two\r\nTab\t\"quoted\"\\";
    for (int control = 0; control < 32; ++control) {
        text.push_back(static_cast<char>(control));
    }
    const auto decoded = json::parse(solar::json_writer::quote(text));
    require(decoded && decoded->isString() && decoded->string() == text,
            "Form text must round-trip JSON control characters");
}

void automaticSoups() {
    for (const char *name :
         {"minecraft:mushroom_stew", "minecraft:rabbit_stew", "minecraft:beetroot_soup", "minecraft:suspicious_stew"}) {
        Fixture fixture;
        fixture.item(1, name);
        fixture.use();
        require(fixture.context.uses.size() == 1 &&
                    solar::itemIdentifier(fixture.context.uses.front().mItemInHand) == name,
                "Automatic must preserve the standard soup behavior");
    }
}

}

int main() {
    try {
        inventoryChoicesAndSchema();
        customSelectionAndRefill();
        missingSelectionAndRestore();
        stableFormSnapshot();
        formTextEscaping();
        automaticSoups();
        std::cout << "AutoSoup inventory slider, selection persistence, snapshot stability and item use passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
