#include "ResidencyMath.h"

// 바꿔야 할 텍스처를 골라 전송 요청과 취소 목록을 만든다(Docs/Design/TextureStreaming 4.7·4.10절).
namespace rocks::streaming {

namespace {

using detail::PlannedTexture;
using detail::SaturatingSubtract;

// 올리는 순서의 가중치다(UE와 같은 값).
constexpr int32 LoadInVisible = 1024;
constexpr int32 LoadInFirst = 512;
constexpr int32 LoadInImportant = 256;
// 내리는 순서의 가중치다. 다시 급히 올릴 일이 적은 것부터 내린다.
constexpr int32 LoadOutNotFirst = 1024;
constexpr int32 LoadOutHidden = 512;

// 이보다 많은 mip이 모자라면 급하다. 저해상도로 보이는 텍스처는 더 작은 값을 쓴다.
constexpr uint32 ImportantMissingMips = 2;
constexpr uint32 ImportantMissingMipsLowResolution = 1;

// 진행 중인 올림이 목표보다 이만큼 더 많은 것은 그대로 둔다. 요구가 한 mip 오르내릴 때마다 취소하지
// 않게 한다.
constexpr uint32 AllowedExtraMips = 1;

// 승인한 pin의 모자란 mip도 먼저 올린다. 곧 보일 텍스처라 아직 화면에 없을 때가 많다. 숨은 것으로
// 치면 카메라가 움직이는 동안 보이는 올림이 자리를 다 쓴다.
bool IsLoadedFirst(const PlannedTexture& texture) noexcept {
    return texture.forcedFull || texture.desc.terrain || texture.desc.highPriority ||
           texture.pinnedMips > texture.residentMips;
}

// target이 지금보다 많이 큰지다.
bool MissesManyMips(const PlannedTexture& texture, uint32 target) noexcept {
    const uint32 allowed = texture.result.looksLowResolution ? ImportantMissingMipsLowResolution
                                                             : ImportantMissingMips;
    return target > texture.residentMips && target - texture.residentMips > allowed;
}

// 화면에 보이는 만큼이 모자란지다. UE는 목표가 보이는 mip보다 크면 급하지 않은 것으로 본다. 그러면
// 등 뒤의 가까운 물체와 앞의 먼 물체가 함께 쓰는 텍스처를 늦게 읽는다.
bool IsUrgent(const PlannedTexture& texture) noexcept {
    const TextureResidency& result = texture.result;
    const uint32 shown = math::Min(result.budgetedMips, result.visibleMips);
    return shown > texture.residentMips &&
           (IsLoadedFirst(texture) || MissesManyMips(texture, shown));
}

int32 LoadPriorityOf(const PlannedTexture& texture, uint32 decayFrames) noexcept {
    const TextureResidency& result = texture.result;
    const uint32 target = result.budgetedMips;
    const bool visible = texture.residentMips < result.visibleMips;
    const bool first = IsLoadedFirst(texture);
    if (target < texture.requestedMips) {
        return (first ? 0 : LoadOutNotFirst) + (visible ? 0 : LoadOutHidden);
    }

    return (visible ? LoadInVisible : detail::HiddenPriority(texture.unseenFrames, decayFrames)) +
           (first ? LoadInFirst : 0) + (MissesManyMips(texture, target) ? LoadInImportant : 0);
}

// 전송으로 갈 mip 수다. 작은 텍스처를 만들 자리도 없었던 내림은 꼬리까지 간다.
uint32 TargetMipsOf(const PlannedTexture& texture) noexcept {
    const uint32 budgeted = texture.result.budgetedMips;
    return texture.memoryLimit.shrinksToTail && budgeted < texture.residentMips
               ? texture.desc.residentTailMips
               : budgeted;
}

// 진행 중인 전송이 이제 맞지 않는지다: 너무 많이 올리거나, 필요한 상주 mip을 내린다.
bool MustCancel(const PlannedTexture& texture) noexcept {
    const uint32 target = TargetMipsOf(texture);
    return texture.requestedMips > math::Max(texture.residentMips, target + AllowedExtraMips) ||
           texture.requestedMips < math::Min(texture.residentMips, target);
}

} // namespace

// 계산을 시작한 뒤로 요청의 뜻이 달라지지 않았는지다. 달라졌으면 다음 계산이 새 값으로 정한다.
bool ResidencyPlanner::IsUnchanged(usize textureIndex) const noexcept {
    const TextureRow* row = textures_.FindAt(textureIndex);
    const PlannedTexture& texture = plannedTextures_[textureIndex];
    return row != nullptr && row->residentMips == texture.residentMips &&
           row->requestedMips == texture.requestedMips &&
           row->desc.revision == texture.desc.revision &&
           row->desc.mipCount == texture.desc.mipCount &&
           row->desc.residentTailMips == texture.desc.residentTailMips;
}

void ResidencyPlanner::BuildRequests() noexcept {
    // 지금 진행 중인 전송이 만드는 텍스처를 먼저 뺀다. 내림은 올림보다 먼저 끝난다고 보고
    // 내림에서만 뺀다.
    uint64 outBytes = cycleSettings_.temporaryBytes;
    uint64 inBytes = cycleSettings_.temporaryBytes;
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        const TextureRow* row = textures_.FindAt(index);
        if (row == nullptr || row->requestedMips == row->residentMips) {
            continue;
        }

        const uint64 pendingBytes = row->desc.BytesFor(row->requestedMips);
        outBytes = SaturatingSubtract(outBytes, pendingBytes);
        if (row->requestedMips > row->residentMips) {
            inBytes = SaturatingSubtract(inBytes, pendingBytes);
        }
    }

    order_.Clear();
    for (usize index = 0; index < cycleTextures_; ++index) {
        PlannedTexture& texture = plannedTextures_[index];
        TextureResidency& result = texture.result;
        const uint32 target = TargetMipsOf(texture);
        if (!texture.alive || target == texture.requestedMips || !IsUnchanged(index)) {
            continue;
        }

        if (texture.requestedMips == texture.residentMips) {
            // 같은 크기를 할당하다 실패한 내림이다. 더 작은 목표만 다시 해 본다.
            if (texture.failedOutMips != 0 && target < texture.residentMips &&
                target >= texture.failedOutMips) {
                ++stats_.failedStreamOuts;
                continue;
            }

            result.loadPriority = LoadPriorityOf(texture, cycleSettings_.priorityDecayFrames);
            (void)order_.TryPushBack(static_cast<uint32>(index));
        } else if (MustCancel(texture)) {
            texture.listed = true;
            (void)cancellations_.TryPushBack(
                StreamingTextureHandle{SlotHandle{static_cast<uint32>(index), texture.generation}});
        }
    }

    order_.Sort([this](uint32 left, uint32 right) noexcept {
        const int32 leftPriority = plannedTextures_[left].result.loadPriority;
        const int32 rightPriority = plannedTextures_[right].result.loadPriority;
        return leftPriority != rightPriority
                   ? leftPriority > rightPriority
                   : detail::WinsTie(plannedTextures_[left].desc.tieBreaker, left,
                                     plannedTextures_[right].desc.tieBreaker, right);
    });

    // 한 방향의 요청을 담고, 자리가 없어 막힌 첫 전송의 크기를 돌려준다(없으면 0). 막히면 그 방향은
    // 거기서 멈춘다. 작은 것을 계속 먼저 보내면 큰 전송이 자리를 얻지 못하기 때문이다. 진행 중인
    // 전송이 끝나면 다음 계산에서 나간다. 상한보다 큰 올림은 다른 올림이, 큰 내림은 다른
    // 전송이 하나도 없을 때 나간다.
    const auto addRequests = [this](Array<MipTransferRequest>& requests, bool streamsOut,
                                    uint64 available) noexcept {
        uint64 blockedBytes = 0;
        for (const uint32 index : order_) {
            PlannedTexture& texture = plannedTextures_[index];
            const uint32 target = TargetMipsOf(texture);
            if ((target < texture.residentMips) != streamsOut) {
                continue;
            }

            const uint64 bytes = texture.desc.BytesFor(target);
            const bool fits = bytes <= available || available == cycleSettings_.temporaryBytes;
            if (blockedBytes != 0 || !fits) {
                blockedBytes = blockedBytes != 0 ? blockedBytes : bytes;
                ++stats_.deferredTransfers;
                continue;
            }

            available = SaturatingSubtract(available, bytes);
            texture.listed = true;
            (void)requests.TryPushBack(MipTransferRequest{
                .texture = StreamingTextureHandle{SlotHandle{index, texture.generation}},
                .residentMips = texture.residentMips,
                .targetMips = target,
                .priority = texture.result.loadPriority,
                .urgent = IsUrgent(texture),
                .revision = texture.desc.revision});
        }

        return blockedBytes;
    };
    // 내림의 자리는 진행 중인 올림도 뺀 것이다. 올림이 끊이지 않으면 큰 내림이 끝내 나가지
    // 못하므로, 막힌 내림이 쓸 자리를 새 올림에서 남겨 둔다.
    const uint64 blockedOutBytes = addRequests(streamOuts_, true, outBytes);
    stats_.deferredStreamOuts = stats_.deferredTransfers;
    (void)addRequests(streamIns_, false, SaturatingSubtract(inBytes, blockedOutBytes));
}

} // namespace rocks::streaming
