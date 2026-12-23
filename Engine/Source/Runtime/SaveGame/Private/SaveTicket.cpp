#include <SaveGame/SaveTicket.h>

#include <Core/Move.h>
#include "SaveRequest.h"

namespace rocks {

SaveTicket::SaveTicket() noexcept = default;

SaveTicket::SaveTicket(SharedPtr<SaveRequest>&& request) noexcept : request_(Move(request)) {
}

SaveTicket::SaveTicket(SaveTicket&& other) noexcept = default;

SaveTicket& SaveTicket::operator=(SaveTicket&& other) noexcept {
    if (this != &other) {
        Reset();
        request_ = Move(other.request_);
    }

    return *this;
}

SaveTicket::~SaveTicket() {
    Reset();
}

bool SaveTicket::IsValid() const noexcept {
    return static_cast<bool>(request_);
}

bool SaveTicket::IsDone() const noexcept {
    return request_ && request_->IsDelivered();
}

void SaveTicket::Reset() noexcept {
    if (request_) {
        // 콜백이 쥔 것의 소멸자가 이 티켓을 다시 만질 수 있으므로 먼저 비운다.
        const SharedPtr<SaveRequest> request = Move(request_);
        request->Drop();
    }
}

} // namespace rocks
