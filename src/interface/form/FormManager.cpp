#include "solar/interface/form/FormManager.h"

#include <memory>
#include <utility>

namespace solar {

uint32_t FormManager::open(FormResponse onResponse) {
    if (pending_.size() >= kMaximumPending) {
        pending_.erase(pending_.begin());
    }
    const auto id = nextId_++;
    if (nextId_ < kFirstFormId) {
        nextId_ = kFirstFormId;
    }
    pending_[id] = std::move(onResponse);
    return id;
}

bool FormManager::handleResponse(const ModalFormResponsePacket &response) {
    const auto found = pending_.find(response.mFormId);
    if (found == pending_.end()) {
        return false;
    }
    auto callback = std::move(found->second);
    pending_.erase(found);
    std::unique_ptr<json::Value> values;
    if (response.mHasFormData) {
        values = json::parse(response.mFormData);
    }
    callback(values.get());
    return true;
}

}
