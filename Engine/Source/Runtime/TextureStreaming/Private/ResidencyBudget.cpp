#include "ResidencyMath.h"

#include <Base/NumericLimits.h>

// 풀 예산을 텍스처에 나눈다(Docs/Design/TextureStreaming 4.5·4.10절).
namespace rocks::streaming {

namespace {

using detail::PlannedTexture;

// 깎는 순서를 정하는 가중치다. 큰 것이 늘 앞선다(UE와 같은 값).
constexpr int32 RetentionKeep = 2048;
constexpr int32 RetentionVisible = 1024;
constexpr int32 RetentionNotHuge = 512;
constexpr int32 RetentionCheapOrImportant = 256;

int32 RetentionPriorityOf(const PlannedTexture& texture, uint32 decayFrames) noexcept {
    const StreamingTextureDesc& desc = texture.desc;
    const TextureResidency& result = texture.result;
    const uint64 bytes = desc.BytesFor(result.idealMips);
    const bool huge = bytes >= detail::HugeTextureBytes && !desc.lightmap;
    const bool keep = desc.terrain || texture.forcedFull || (result.looksLowResolution && !huge);
    // 처음 깎을 mip이 보이는 mip인지다. 아무도 쓰지 않는 텍스처는 두 mip 수가 모두 최소라 같지만
    // 보이는 것이 아니다(UE는 여기서 보이는 것으로 본다). 보이는 것으로 치면 오래 쓰지 않은
    // 텍스처가 방금 시야를 벗어난 텍스처보다 오래 남는다.
    const bool visible = result.visibleMips >= result.hiddenMips && texture.isSeen;

    int32 priority = 0;
    priority += keep ? RetentionKeep : 0;
    priority += visible ? RetentionVisible : 0;
    // 아무도 쓰지 않는 텍스처의 바라는 크기는 늘 가장 작다. 그래서 작은 텍스처로 치지 않는다.
    priority += texture.isWanted && !huge ? RetentionNotHuge : 0;
    priority += desc.highPriority || (texture.isWanted && bytes <= detail::SmallTextureBytes)
                    ? RetentionCheapOrImportant
                    : 0;
    priority += visible ? 0 : detail::HiddenPriority(texture.unseenFrames, decayFrames);
    return priority;
}

// 바이트가 실제로 줄어드는 다음 mip 수다. 최소까지 그런 수가 없으면 지금 값이다: 깎아도 돌아오는
// 메모리가 없다.
uint32 CheaperMipsOf(const PlannedTexture& texture) noexcept {
    const TextureResidency& result = texture.result;
    const uint64 bytes = texture.desc.BytesFor(result.budgetedMips);
    for (uint32 mips = result.budgetedMips; mips > result.minMips;) {
        --mips;
        if (texture.desc.BytesFor(mips) < bytes) {
            return mips;
        }
    }

    return result.budgetedMips;
}

} // namespace

// 문서 5.10.1절의 share다.
uint64 ResidencyPlanner::AvailableBytes() const noexcept {
    const uint64 pool = cycleSettings_.poolBytes;
    const uint64 margin = cycleSettings_.marginBytes;
    uint64 available = pool > nonStreamingBytes_ ? pool - nonStreamingBytes_ : 0;
    available = available > margin ? available - margin : 0;
    if (deviceBytes_ == UnknownDeviceBytes || pool == NumericLimits<uint64>::Max()) {
        return available;
    }

    // 장치에 자리가 넉넉하면 비스트리밍의 몫을 풀에서 빼지 않는다. 풀이 작은 등급에서 비스트리밍이
    // 풀을 다 차지하는 일을 막는다(UE와 같다).
    const uint64 device = math::Min(deviceBytes_ > margin ? deviceBytes_ - margin : 0, pool);
    return cycleSettings_.limitToDevice || device > available ? device : available;
}

void ResidencyPlanner::UpdateEffectiveBudget() noexcept {
    const uint64 pool = cycleSettings_.poolBytes;
    const uint64 margin = cycleSettings_.marginBytes;
    const uint64 available = AvailableBytes();

    // 줄 때는 바로 줄인다. 늘 때는 잠깐 흔들린 것이 아닌지 보고 늘린다: 많이 늘었으면 바로, 조금
    // 늘었으면 그대로 이어진 뒤에 늘린다.
    const bool grows = available > streamingBudget_ &&
                       available - streamingBudget_ > cycleSettings_.temporaryBytes &&
                       available - streamingBudget_ - cycleSettings_.temporaryBytes > margin;
    const bool settingsChanged = !budgetKnown_ || pool != budgetPoolBytes_ ||
                                 margin != budgetMarginBytes_ ||
                                 cycleSettings_.temporaryBytes != budgetTemporaryBytes_ ||
                                 cycleSettings_.limitToDevice != budgetLimitsToDevice_;
    if (settingsChanged || available < streamingBudget_ || grows) {
        streamingBudget_ = available;
        growingBudget_ = 0;
    } else if (available > streamingBudget_) {
        GrowBudgetSlowly(available);
    } else {
        growingBudget_ = 0;
    }

    // 고정분은 계획과 오가는 바이트다. 돌아온 텍스처의 요구가 계획에 더해지므로 그 몫도 바로
    // 돌아와야 한다. 위의 판단에 넣으면 자리가 있는데도 mip을 깎는다.
    effectiveBudget_ = streamingBudget_ > fixedBytes_ ? streamingBudget_ - fixedBytes_ : 0;

    budgetPoolBytes_ = pool;
    budgetMarginBytes_ = margin;
    budgetTemporaryBytes_ = cycleSettings_.temporaryBytes;
    budgetLimitsToDevice_ = cycleSettings_.limitToDevice;
    budgetKnown_ = true;

    stats_.effectiveBudgetBytes = effectiveBudget_;
    stats_.growingBudgetBytes = growingBudget_ != 0 ? growingBudget_ - streamingBudget_ : 0;
}

void ResidencyPlanner::GrowBudgetSlowly(uint64 available) noexcept {
    // 이 분기를 따로 두지 않으면 (임시 상한 + 여유분)보다 작은 풀은 한 번 준 예산을 끝내 돌려받지
    // 못한다(UE가 그렇다). 기다리는 동안 가장 작았던 몫만 이어진 것이다.
    if (growingBudget_ == 0) {
        growingBudget_ = available;
        growingFrames_ = 0;
        return;
    }

    growingBudget_ = math::Min(growingBudget_, available);
    growingFrames_ += math::Min(elapsedFrames_, detail::BudgetGrowthFrames - growingFrames_);
    if (growingFrames_ == detail::BudgetGrowthFrames) {
        streamingBudget_ = growingBudget_;
        // 그 뒤에 더 는 몫은 다시 기다린다.
        growingBudget_ = available > streamingBudget_ ? available : 0;
        growingFrames_ = 0;
    }
}

void ResidencyPlanner::DistributeBudget() noexcept {
    // 유지 우선순위가 큰 것부터 늘어놓는다. 같으면 WinsTie가 순서를 하나로 정한다.
    const auto sortByRetention = [this]() noexcept {
        order_.Sort([this](uint32 left, uint32 right) noexcept {
            const int32 leftPriority = plannedTextures_[left].result.retentionPriority;
            const int32 rightPriority = plannedTextures_[right].result.retentionPriority;
            return leftPriority != rightPriority
                       ? leftPriority > rightPriority
                       : detail::WinsTie(plannedTextures_[left].desc.tieBreaker, left,
                                         plannedTextures_[right].desc.tieBreaker, right);
        });
    };

    uint64 budgeted = stats_.requiredBytes;
    order_.Clear();
    for (usize index = 0; index < cycleTextures_; ++index) {
        PlannedTexture& texture = plannedTextures_[index];
        if (!texture.alive) {
            continue;
        }

        texture.result.retentionPriority =
            RetentionPriorityOf(texture, cycleSettings_.priorityDecayFrames);
        const bool canDrop = !texture.desc.terrain && !texture.desc.hierarchicalLod &&
                             texture.result.budgetedMips > texture.result.minMips;
        if (canDrop) {
            (void)order_.TryPushBack(static_cast<uint32>(index));
        }
    }

    // 넘치면 우선순위가 낮은 것부터 한 mip씩 깎는다. 숨은 축소로 이미 양보한 텍스처는 그만큼
    // 건너뛴다. 장치의 할당 단위 때문에 한 mip을 깎아도 바이트가 그대로면 줄어드는 데까지 깎는다.
    if (budgeted > effectiveBudget_) {
        sortByRetention();
        bool changed = true;
        while (changed && budgeted > effectiveBudget_) {
            changed = false;
            for (usize at = order_.Size(); at > 0 && budgeted > effectiveBudget_; --at) {
                PlannedTexture& texture = plannedTextures_[order_[at - 1]];
                TextureResidency& result = texture.result;
                const uint32 cheaper = CheaperMipsOf(texture);
                if (cheaper == result.budgetedMips) {
                    continue;
                }

                changed = true;
                if (texture.missingMips > 0) {
                    --texture.missingMips;
                    continue;
                }

                budgeted -=
                    texture.desc.BytesFor(result.budgetedMips) - texture.desc.BytesFor(cheaper);
                result.budgetedMips = cheaper;
            }
        }
    }

    // 남으면 이미 상주한 mip을 그대로 둔다. 잠깐 필요 없어진 것을 내렸다가 다시 올리는 일을 막는다.
    if (budgeted < effectiveBudget_) {
        order_.Clear();
        for (usize index = 0; index < cycleTextures_; ++index) {
            const PlannedTexture& texture = plannedTextures_[index];
            if (texture.alive && texture.result.budgetedMips <
                                     math::Min(texture.residentMips, texture.result.maxMips)) {
                (void)order_.TryPushBack(static_cast<uint32>(index));
            }
        }

        sortByRetention();
        // 한 바퀴에 텍스처마다 한 mip씩 돌려준다. 자리가 없거나 다 돌려준 것은 목록에서 뺀다.
        while (!order_.IsEmpty() && budgeted < effectiveBudget_) {
            usize remaining = 0;
            for (usize at = 0; at < order_.Size(); ++at) {
                const uint32 index = order_[at];
                PlannedTexture& texture = plannedTextures_[index];
                TextureResidency& result = texture.result;
                const uint64 added = texture.desc.BytesFor(result.budgetedMips + 1) -
                                     texture.desc.BytesFor(result.budgetedMips);
                if (added > effectiveBudget_ - budgeted) {
                    continue;
                }

                budgeted += added;
                ++result.budgetedMips;
                if (result.budgetedMips < math::Min(texture.residentMips, result.maxMips)) {
                    order_[remaining] = index;
                    ++remaining;
                }
            }

            (void)order_.TryResize(remaining);
        }
    }

    stats_.budgetedBytes = budgeted;
    RestoreFreeMips();
    for (usize index = 0; index < cycleTextures_; ++index) {
        const PlannedTexture& texture = plannedTextures_[index];
        if (texture.alive) {
            const TextureResidency& result = texture.result;
            stats_.droppedMips += result.DroppedMips();
            stats_.keptMips +=
                result.budgetedMips > result.idealMips ? result.budgetedMips - result.idealMips : 0;
        }
    }
}

void ResidencyPlanner::RestoreFreeMips() noexcept {
    // 위에서 돌려주는 일은 예산이 남았을 때만 한다. 값이 없는 mip은 예산이 다 찼을 때도 돌려준다.
    // 그러지 않으면 얻는 메모리도 없이 이미 있는 mip을 내린다.
    for (usize index = 0; index < cycleTextures_; ++index) {
        PlannedTexture& texture = plannedTextures_[index];
        TextureResidency& result = texture.result;
        if (!texture.alive) {
            continue;
        }

        const uint32 wanted =
            math::Max(result.idealMips, math::Min(texture.residentMips, result.maxMips));
        while (result.budgetedMips < wanted && texture.desc.BytesFor(result.budgetedMips + 1) ==
                                                   texture.desc.BytesFor(result.budgetedMips)) {
            ++result.budgetedMips;
        }
    }
}

} // namespace rocks::streaming
