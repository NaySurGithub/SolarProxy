#pragma once
#include "Protocol/Types/DataStoreTypes.h"
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>
class Packet;
class BedrockConnection;
namespace solar {
class ModuleContext;
class ModuleHost;
class DduiClickUi {
public:
    bool open(ModuleContext &context);
    bool handleIncoming(ModuleContext &context, BedrockConnection &connection, const std::string &payload);
    void reset();
private:
    void show(ModuleContext &context, ModuleHost &host);
    bool handle(ModuleContext &context, const Packet &packet);
    using Value = DataStoreChangeValue;
    enum class Page { Home, Modules, Settings };
    Page page_ = Page::Home;
    struct Row { std::string id; int toggle; int button; bool visible = true; };
    int32_t form_ = 0;
    int32_t revision_ = 0;
    std::string property_;
    std::set<int32_t> ownedForms_;
    std::set<std::string> ownedProperties_;
    ModuleContext *context_ = nullptr;
    ModuleHost *host_ = nullptr;
    std::string query_;
    int category_ = 0;
    std::vector<Row> rows_;
    std::map<std::string, std::function<void(const DataStoreScalar &)>> handlers_;
    std::map<std::string, int32_t> counts_;
    std::map<std::string, double> clicks_;
    std::vector<DataStoreAction> pending_;
    void home();
    void list();
    void settings(const std::string &id);
    void publish(Value layout);
    void patch(const std::string &path, const Value &value);
    void flush();
    void filter();
    void close();
};
}
