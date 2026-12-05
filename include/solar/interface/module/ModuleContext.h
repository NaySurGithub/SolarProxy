#pragma once

#include "solar/core/Logger.h"
#include "solar/interface/module/Automation.h"
#include "solar/interface/form/CustomForm.h"
#include "solar/interface/form/MenuForm.h"

#include "Network/Client/ClientConnectionRequest.h"
#include "Protocol/Packet.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace solar {

class BlockInteractor;
class BlockWorld;
class FriendList;
class Inventory;
class ModuleHost;
class Teleporter;
class WaypointStore;
class SchematicPlacements;
struct LoadedSchematic;
class World;

class ModuleContext {
public:
    virtual ~ModuleContext() = default;

    virtual void sendToPlayer(const Packet &packet) = 0;
    virtual void sendToServer(const Packet &packet) = 0;
    virtual void flushServer() = 0;
    virtual void message(const std::string &text) = 0;
    virtual void sendChat(const std::string &text) = 0;
    virtual bool showDduiClickUi() { return false; }
    virtual void showForm(const CustomForm &form, FormResponse onResponse) = 0;
    virtual void showMenu(const MenuForm &form, MenuResponse onChoice) = 0;
    virtual const ClientIdentityData &identity() const = 0;
    virtual const Logger &logger() const = 0;
    virtual const World &world() const = 0;
    virtual Inventory &inventory() = 0;
    virtual const BlockWorld &blocks() const = 0;
    virtual Teleporter &teleporter() = 0;
    virtual BlockInteractor &interactor() = 0;
    virtual FriendList &friends() = 0;
    virtual WaypointStore &waypoints() = 0;
    virtual std::shared_ptr<const LoadedSchematic> schematic() const = 0;
    virtual SchematicPlacements &schematicPlacements() = 0;
    virtual std::string serverAddress() const = 0;
    virtual int pingMs() const { return 0; }
    virtual std::string language() const { return "en"; }
    virtual std::optional<std::string> xboxAuthorization() { return std::nullopt; }
    virtual Automation &automation() = 0;
    virtual std::vector<std::string> itemNames() const = 0;
    virtual ModuleHost *moduleHost() = 0;
    virtual void refreshCommands() = 0;
    virtual bool relog() = 0;
};

enum class PacketDirection {
    ClientToServer,
    ServerToClient
};

class PacketEvent {
public:
    PacketEvent(PacketDirection direction, std::shared_ptr<Packet> packet, ModuleContext &context);

    PacketDirection direction() const;
    Packet &packet();
    ModuleContext &context();

    void cancel();
    bool cancelled() const;
    void markModified();
    bool modified() const;

private:
    PacketDirection direction_;
    std::shared_ptr<Packet> packet_;
    ModuleContext &context_;
    bool cancelled_ = false;
    bool modified_ = false;
};

}
