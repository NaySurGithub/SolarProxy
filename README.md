# SolarProxy

A C++17 proxy for Minecraft Bedrock Edition, built on the Falcon.Network, Falcon.Protocol and Falcon.Shared libraries from the Falcon repository.

Minecraft connects to SolarProxy over NetherNet.

## License

The original SolarProxy code is available under the [PolyForm Noncommercial License 1.0.0](LICENSE).
Third-party components and assets are subject to their own license terms.

## Build

Requires CMake 3.25+, Ninja and a C++17 toolchain. Desktop and hosted builds also need OpenSSL and zlib on the host.

```sh
cmake --preset desktop
cmake --build --preset desktop
```

Dependency revisions are pinned in `cmake/Dependencies.cmake`, `cmake/MariaDB.cmake` and `cmake/OpenSSL.cmake`. Use
`-DSOLAR_BUILD_DESKTOP=OFF`, `-DSOLAR_BUILD_HOSTED=OFF` or `-DSOLAR_BUILD_MOBILE=OFF` to skip an application.

The id, name, category and description are required. Settings are declared with `toggle`, `integer`, `decimal`,
`text` and `choice`; their values, bounds and choices are saved, shown by the apps and editable in game. Packet
handlers run only while the module is enabled; `markModified()` re-encodes the packet and `cancel()` drops it.
`onEnable`, `onDisable` and `onTick` (20 times per second) can be overridden.

Every module is also a chat command. `.example` opens a form built from its settings, or toggles the module when it
has none; `.example on` and `.example off` switch it, `.example settings` lists its settings and `.example hide on`
changes one.

Messages sent with `context.message()` carry the Solar prefix. Use `solar/core/ChatStyle.h` for their colors:
`chat::success`, `chat::failure`, `chat::info`, `chat::highlight` and the accent color, which the hosted `color`
setting replaces.

A command is one file in `src/features/commands/`:

```cpp
#include "solar/interface/command/Command.h"

namespace solar {
namespace {

class PingCommand final : public Command {
public:
    PingCommand() : Command({"ping", {"p"}, "Answers pong", ""}) {
    }

    void execute(CommandContext &context) override {
        context.reply("pong");
    }
};

SOLAR_COMMAND(PingCommand);

}
}
```
