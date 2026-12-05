#include "solar/mobile/engine/AccountRegistry.h"
#include "Core/Json/Json.h"
#include <iostream>
#include <map>
#include <stdexcept>
using namespace solar::mobile;
struct Store : CredentialStore {
    std::map<std::string,std::string> values;
    std::optional<std::string> load(const std::string &key) override {
        auto found = values.find(key); return found == values.end() ? std::nullopt : std::optional<std::string>(found->second);
    }
    void store(const std::string &key,const std::string &value) override { values[key] = value; }
    void remove(const std::string &key) override { values.erase(key); }
};
void check(bool value,const char *message) { if (!value) throw std::runtime_error(message); }
int main() {
    try {
        auto store = std::make_shared<Store>(); AccountRegistry registry(store);
        registry.selectIdentity("First", "100"); auto first = registry.currentId();
        registry.selectIdentity("Second", "200"); auto second = registry.currentId();
        check(first != second, "adding a second Microsoft account overwrote the first");
        check(json::parse(registry.listJson())->mArray.size() == 2, "accounts were lost");
        registry.selectIdentity("First renamed", "100");
        check(registry.currentId() == first, "reconnecting the same Xbox profile duplicated the account");
        check(json::parse(registry.listJson())->mArray.size() == 2, "reconnecting duplicated an account");
        AccountRegistry restored(store); check(restored.currentId() == first, "selected account was not persisted");
        restored.select(second); check(restored.currentId() == second, "account selection failed");
        restored.remove(second); check(json::parse(restored.listJson())->mArray.size() == 1, "account removal failed");
        bool rejected = false; try { restored.selectIdentity("", "300"); } catch (const std::invalid_argument &) { rejected = true; }
        check(rejected, "an incomplete Xbox identity was accepted");
        std::cout << "Account registry regression tests passed\n"; return 0;
    } catch (const std::exception &error) { std::cerr << error.what() << '\n'; return 1; }
}
