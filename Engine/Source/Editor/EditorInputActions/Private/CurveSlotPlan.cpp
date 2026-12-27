#include "CurveSlotPlan.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

bool HasSlot(Span<const uint32> slots, uint32 slot) noexcept {
    for (const uint32 value : slots) {
        if (value == slot) {
            return true;
        }
    }

    return false;
}

} // namespace

CurveSlotPlan::CurveSlotPlan(Allocator& allocator) noexcept : kept_(allocator) {
}

Result<void> CurveSlotPlan::TryBuild(Span<const uint32> slots, usize assetCount) noexcept {
    Array<uint32> kept(kept_.GetAllocator());
    for (usize index = 0; index < assetCount; ++index) {
        const uint32 slot = static_cast<uint32>(index);
        if (!HasSlot(slots, slot)) {
            continue;
        }

        if (auto pushed = kept.TryPushBack(slot); !pushed) {
            return pushed;
        }
    }

    kept_ = Move(kept);
    assetCount_ = assetCount;
    return Result<void>::Success();
}

uint32 CurveSlotPlan::Moved(uint32 slot) const noexcept {
    for (usize index = 0; index < kept_.Size(); ++index) {
        if (kept_[index] == slot) {
            return static_cast<uint32>(index);
        }
    }

    return slot;
}

} // namespace rocks::editor
