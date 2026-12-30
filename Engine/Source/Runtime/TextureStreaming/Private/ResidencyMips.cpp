#include "ResidencyMath.h"

// 텍스처 하나의 허용 범위와 이상적 mip 수를 정한다(Docs/Design/TextureStreaming 4.2·4.3·4.10절).
namespace rocks::streaming {

namespace {

using detail::PlannedTexture;

// 요구가 최대 해상도의 (크기 계수 × 이 값)배 이상이면 "저해상도로 보임"이다(UE와 같다).
constexpr double LowResolutionRatio = 2.0;

// mip 수의 허용 범위와, 최대를 낮춘 이유를 result에 적는다. PlannedTexture::reachableMips를
// 돌려준다.
uint32 PlanMipRange(const PlannedTexture& texture, TextureResidency& result) noexcept {
    const StreamingTextureDesc& desc = texture.desc;
    const uint32 count = desc.mipCount;
    const uint32 tail = desc.residentTailMips;
    const auto lower = [tail](uint32 mips, uint32 amount) noexcept {
        return amount < mips - tail ? mips - amount : tail;
    };

    // 먼저 뺀 것은 그룹의 상한에 이미 들어 있으므로 두 번 깎이지 않는다. 전역 값은 그 뒤에 뺀다.
    const uint32 cinematic = desc.forceResident && desc.useCinematicMips ? 0 : desc.cinematicMips;
    uint32 maximum = lower(lower(count, cinematic), desc.mipBias);
    if (desc.groupMaxMips != 0) {
        maximum = math::Clamp(desc.groupMaxMips, tail, maximum);
    }

    maximum = lower(maximum, desc.globalMipBias);
    if (maximum < count) {
        result.limits = result.limits | MipLimitReason::Bias;
    }

    const uint32 required = count - desc.optionalMips;
    const uint32 reachable =
        desc.optionalMipsAvailable ? maximum : math::Min(maximum, math::Max(required, tail));
    const bool optionalUsable = desc.optionalMipsAvailable && texture.residentMips >= required;
    if (!optionalUsable && maximum > required) {
        maximum = required;
        result.limits = result.limits | MipLimitReason::OptionalMips;
    }

    if (texture.failedMips != 0 && maximum >= texture.failedMips) {
        maximum = math::Max(texture.failedMips - 1, tail);
        result.limits = result.limits | MipLimitReason::Failure;
    }

    if (texture.memoryLimit.maxMips != 0 && maximum > texture.memoryLimit.maxMips) {
        maximum = math::Max(texture.memoryLimit.maxMips, tail);
        result.limits = result.limits | MipLimitReason::Memory;
    }

    result.maxMips = maximum;
    result.minMips = tail;
    if (desc.streamedMips > 0) {
        const uint32 streamed = math::Min(static_cast<uint32>(desc.streamedMips), count);
        result.minMips = math::Clamp(count - streamed, tail, maximum);
    }

    return reachable;
}

} // namespace

void ResidencyPlanner::PlanTexture(PlannedTexture& texture) const noexcept {
    const StreamingTextureDesc& desc = texture.desc;
    TextureResidency result;
    result.residentMips = texture.residentMips;
    result.requestedMips = texture.requestedMips;
    texture.reachableMips = PlanMipRange(texture, result);
    texture.pinnedMips = 0;

    double hiddenSize = texture.hiddenSize;
    double visibleSize = texture.visibleSize;
    // mip 수 M의 긴 변은 2^(M − 1) texel이다.
    const double largestSize = static_cast<double>(1ull << (result.maxMips - 1));
    if (hiddenSize > 0.0 || visibleSize > 0.0) {
        const double wanted = math::Max(hiddenSize, visibleSize);
        result.looksLowResolution =
            math::Max(wanted, largestSize) >= largestSize * (desc.assetScale * LowResolutionRatio);
        hiddenSize *= desc.assetScale;
        visibleSize *= desc.assetScale;
    }

    // 정해진 크기로 그리는 곳은 그 크기가 그대로 필요하다. 늘 보이는 것으로 친다.
    hiddenSize = math::Max(hiddenSize, texture.fixedSize);
    visibleSize = math::Max(visibleSize, texture.fixedSize);

    // 크기를 정하지 않는 기록만 있으면 보이는지만으로 정한다.
    const bool unsizedOnly = texture.useCount != 0 && !texture.hasSizedUse;
    if (unsizedOnly && texture.unsizedUnseenFrames != detail::NeverSeenFrames) {
        hiddenSize = largestSize;
        visibleSize =
            texture.unsizedUnseenFrames <= cycleSettings_.visibleFrames ? largestSize : 0.0;
    }

    if (texture.needsAllMips || desc.usedAnywhere) {
        hiddenSize = math::Max(hiddenSize, largestSize);
    }

    if (texture.showsAllMips || desc.usedAnywhere) {
        visibleSize = math::Max(visibleSize, largestSize);
    }

    texture.forcedFull = desc.forceResident || texture.loadsFully;
    if (texture.forcedFull) {
        hiddenSize = detail::FullMipsSize;
    }

    // 필요한 크기를 모르는 기록이 있다. 다음 계산이나 관찰 지점이 생긴 뒤의 계산이 안다.
    result.sizeUnknown = texture.usesAddedCycle == cycle_ || texture.hasUnmeasuredUse ||
                         (unsizedOnly && texture.hasUnmeasuredUnsizedUse);
    texture.isSeen = visibleSize > 0.0 || result.sizeUnknown;
    texture.isWanted = hiddenSize > 0.0 || texture.isSeen;
    result.visibleMips = detail::MipsForSize(visibleSize, result.minMips, result.maxMips);
    const uint32 fullHiddenMips = detail::MipsForSize(hiddenSize, result.minMips, result.maxMips);
    if (desc.terrain || texture.forcedFull || texture.needsAllMips || result.looksLowResolution) {
        result.hiddenMips = fullHiddenMips;
        texture.missingMips = 0;
    } else {
        result.hiddenMips = detail::MipsForSize(hiddenSize * cycleSettings_.hiddenScale,
                                                result.minMips, result.maxMips);
        // 숨은 축소로 이미 양보한 mip이다. 예산이 모자랄 때 이만큼은 먼저 넘어간다.
        const uint32 kept = math::Max(result.visibleMips, result.hiddenMips);
        texture.missingMips = fullHiddenMips > kept ? fullHiddenMips - kept : 0;
    }

    // 크기를 알 때까지 지금 있는 것(올리는 중이면 그 목표)을 지킨다.
    const uint32 held = math::Min(texture.requestedMips, result.maxMips);
    if (result.sizeUnknown && held > math::Max(result.visibleMips, result.hiddenMips)) {
        result.visibleMips = held;
        texture.missingMips = 0;
    }

    result.idealMips = math::Max(result.visibleMips, result.hiddenMips);
    result.budgetedMips = result.idealMips;
    texture.result = result;
}

} // namespace rocks::streaming
