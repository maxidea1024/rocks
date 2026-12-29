#include "ResidencyMath.h"

// pin을 승인하고 최소 mip을 올린다(Docs/Design/TextureStreaming 5.10.4절).
namespace rocks::streaming {

namespace {

using detail::PlannedTexture;
using detail::SaturatingSubtract;

// 예산이 아무리 모자라도 남는 mip 수다. 지형과 HLOD는 예산을 나눌 때 깎지 않으므로 이상적 mip이다.
uint32 KeptMipsOf(const PlannedTexture& texture) noexcept {
    const TextureResidency& result = texture.result;
    return texture.desc.terrain || texture.desc.hierarchicalLod ? result.idealMips : result.minMips;
}

} // namespace

void ResidencyPlanner::ApprovePins() noexcept {
    if (pins_.IsEmpty()) {
        return;
    }

    uint64 room = effectiveBudget_;
    for (usize index = 0; index < cycleTextures_; ++index) {
        const PlannedTexture& texture = plannedTextures_[index];
        if (texture.alive) {
            room = SaturatingSubtract(room, texture.desc.BytesFor(KeptMipsOf(texture)));
        }
    }

    const auto find = [this](const ResidencyPin& pin) noexcept -> PlannedTexture* {
        const usize index = pin.texture.slot.index;
        if (index >= cycleTextures_) {
            return nullptr;
        }

        PlannedTexture& texture = plannedTextures_[index];
        return texture.alive && texture.generation == pin.texture.slot.generation ? &texture
                                                                                  : nullptr;
    };
    pinOrder_.Sort([&](uint32 left, uint32 right) noexcept {
        const ResidencyPin& first = pins_[left];
        const ResidencyPin& second = pins_[right];
        if (first.priority != second.priority) {
            return first.priority > second.priority;
        }

        if (first.approved != second.approved) {
            return first.approved;
        }

        const PlannedTexture* firstTexture = find(first);
        const PlannedTexture* secondTexture = find(second);
        const uint64 firstBreaker = firstTexture != nullptr ? firstTexture->desc.tieBreaker : 0;
        const uint64 secondBreaker = secondTexture != nullptr ? secondTexture->desc.tieBreaker : 0;
        return firstBreaker != secondBreaker ? firstBreaker > secondBreaker : left < right;
    });

    for (const uint32 index : pinOrder_) {
        PlannedTexture* texture = find(pins_[index]);
        if (texture == nullptr) {
            continue;
        }

        ResidencyPinResult& result = pinResults_[index];
        result.mips = math::Min(pins_[index].mips, texture->reachableMips);
        result.failed = texture->failedMips != 0 && result.mips >= texture->failedMips;
        // 장치에 자리가 없는 것은 실패가 아니라 거절이다. 자리가 나면 다시 승인된다.
        const uint32 memoryMips = texture->memoryLimit.maxMips;
        if (result.failed || (memoryMips != 0 && result.mips > memoryMips)) {
            continue;
        }

        // 같은 텍스처의 앞 pin이 이미 맡은 바이트는 다시 세지 않는다.
        const uint32 kept = math::Max(KeptMipsOf(*texture), texture->pinnedMips);
        const uint64 extra =
            result.mips > kept ? texture->desc.BytesFor(result.mips) - texture->desc.BytesFor(kept)
                               : 0;
        if (extra > room) {
            continue;
        }

        room -= extra;
        stats_.pinnedBytes += extra;
        result.approved = true;
        texture->pinnedMips = math::Max(texture->pinnedMips, result.mips);
    }

    for (usize index = 0; index < cycleTextures_; ++index) {
        PlannedTexture& texture = plannedTextures_[index];
        if (texture.alive && texture.pinnedMips != 0) {
            ApplyPin(texture);
        }
    }
}

void ResidencyPlanner::ApplyPin(PlannedTexture& texture) noexcept {
    TextureResidency& result = texture.result;
    // 선택 mip은 필수 mip이 다 올라온 뒤의 계산에서 최대가 늘어야 들어간다.
    const uint32 pinned = math::Min(texture.pinnedMips, result.maxMips);
    const uint32 ideal = result.idealMips;
    result.minMips = math::Max(result.minMips, pinned);
    result.visibleMips = math::Max(result.visibleMips, pinned);
    result.idealMips = math::Max(ideal, pinned);
    result.budgetedMips = result.idealMips;
    stats_.requiredBytes += texture.desc.BytesFor(result.idealMips) - texture.desc.BytesFor(ideal);
}

} // namespace rocks::streaming
