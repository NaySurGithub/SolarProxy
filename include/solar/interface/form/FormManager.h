#pragma once

#include "solar/interface/form/CustomForm.h"

#include "Protocol/Packets/ModalFormResponsePacket.h"

#include <cstdint>
#include <map>

namespace solar {

class FormManager {
public:
    uint32_t open(FormResponse onResponse);
    bool handleResponse(const ModalFormResponsePacket &response);

private:
    static constexpr uint32_t kFirstFormId = 0x5f000000;
    static constexpr size_t kMaximumPending = 16;

    uint32_t nextId_ = kFirstFormId;
    std::map<uint32_t, FormResponse> pending_;
};

}
