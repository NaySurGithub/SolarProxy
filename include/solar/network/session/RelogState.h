#pragma once

#include "Core/Utility/UUID.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packet.h"
#include "Protocol/Types/ContainerType.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

class ServerboundLoadingScreenPacket;

namespace solar {

class RelogState {
public:
    static bool observes(MinecraftPacketIds id);
    void observe(const Packet &packet, uint64_t selfRuntime, int64_t selfUnique);
    std::vector<std::shared_ptr<Packet>> clearPackets(uint64_t selfRuntime, int64_t selfUnique);

    void setIdentitySwap(uint64_t oldRuntime, uint64_t newRuntime, int64_t oldUnique, int64_t newUnique);
    void rebaseTicks();
    bool translates(MinecraftPacketIds id) const;
    void toServer(Packet &packet);
    void toClient(Packet &packet);

    uint32_t reserveLoadingScreens(uint32_t count);
    void expectLoadingScreenEnd(uint32_t id);
    bool consumeLoadingScreen(const ServerboundLoadingScreenPacket &packet);
    bool loadingScreenEnded() const;
    void finishLoadingScreens();

private:
    struct Container {
        bool open = false;
        int8_t windowId = 0;
        ContainerType type = ContainerType::None;
    };

    void swapIds(Packet &packet);
    void swapRuntime(uint64_t &value) const;
    void swapRuntime(int64_t &value) const;
    void swapUnique(int64_t &value) const;
    void swapUnique(uint64_t &value) const;

    std::set<std::string> objectives_;
    std::set<int64_t> actors_;
    std::map<std::string, std::pair<Uuid, int64_t>> players_;
    std::set<int64_t> bossBars_;
    std::set<int32_t> effects_;
    std::map<uint32_t, int32_t> volumes_;
    Container container_;
    Uuid selfUuid_;

    bool swapActive_ = false;
    uint64_t oldRuntime_ = 0;
    uint64_t newRuntime_ = 0;
    int64_t oldUnique_ = 0;
    int64_t newUnique_ = 0;
    bool tickRebase_ = false;
    bool tickMapped_ = false;
    uint64_t tickOffset_ = 0;

    uint32_t loadingFirst_ = 0;
    uint32_t loadingCount_ = 0;
    uint32_t loadingAwaited_ = 0;
    bool loadingEnded_ = false;
    uint32_t nextLoadingId_ = 0x7F000000;
};

}
