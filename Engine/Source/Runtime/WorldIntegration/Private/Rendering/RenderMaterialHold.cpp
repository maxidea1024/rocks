#include "RenderMaterialHoldList.h"

#include <Core/Move.h>
#include <WorldIntegration/Rendering/RenderMaterialHold.h>

namespace rocks {

RenderMaterialHold::~RenderMaterialHold() {
    Reset();
}

RenderMaterialHold::RenderMaterialHold(RenderMaterialHold&& other) noexcept
    : list_(Move(other.list_)), slot_(other.slot_) {
}

RenderMaterialHold& RenderMaterialHold::operator=(RenderMaterialHold&& other) noexcept {
    if (this != &other) {
        Reset();
        list_ = Move(other.list_);
        slot_ = other.slot_;
    }

    return *this;
}

bool RenderMaterialHold::IsValid() const noexcept {
    return !list_.IsExpired();
}

RenderMaterialHoldState RenderMaterialHold::State() const noexcept {
    const SharedPtr<detail::RenderMaterialHoldList> list = list_.Lock();
    return list ? list->StatusOf(slot_).state : RenderMaterialHoldState::Empty;
}

bool RenderMaterialHold::IsSettled() const noexcept {
    return State() != RenderMaterialHoldState::Loading;
}

ErrorCode RenderMaterialHold::Error() const noexcept {
    const SharedPtr<detail::RenderMaterialHoldList> list = list_.Lock();
    return list ? list->StatusOf(slot_).error : ErrorCode::None;
}

void RenderMaterialHold::Reset() noexcept {
    const SharedPtr<detail::RenderMaterialHoldList> list = list_.Lock();
    list_.Reset();
    if (list) {
        list->Release(slot_);
    }
}

} // namespace rocks
