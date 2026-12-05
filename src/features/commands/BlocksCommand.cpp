#include "solar/interface/command/Command.h"
#include "solar/interface/module/BlockPicker.h"

namespace solar {
namespace {

class BlocksCommand final : public Command {
public:
    BlocksCommand() : Command({"blocks", {"blockpicker", "picker"}, "Picks Xray's blocks and their ESP colors", ""}) {
    }

    void execute(CommandContext &context) override {
        openBlockPicker(context.session(), context.modules());
    }
};

SOLAR_COMMAND(BlocksCommand);

}
}
