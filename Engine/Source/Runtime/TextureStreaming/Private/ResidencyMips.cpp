#include "ResidencyMath.h"

// 텍스처 하나의 허용 범위와 이상적 mip 수를 정한다(Docs/Design/TextureStreaming 4.2·4.3·4.10절).
namespace rocks::streaming {

namespace {

using detail::PlannedTexture;

// 요구가 최대 해상도의 (크기 계수 × 이 값)배 이상이면 "저해상도로 보임"이다(UE와 같다).
constexpr double LowResolutionRatio = 2.0;

// mip 수의 허용 범위와, 최대를 낮춘 이유를 result에 적는다.
void PlanMipRange(const PlannedTexture& texture, uint64 temporaryBytes,
                  TextureResidency& result) noexcept {
    const StreamingTextureDesc& desc = texture.desc;
    const uint32 count = desc.mipCount;
    const uint32 tail = desc.residentTailMips;
    uint32 maximum = count;

    const uint32 cinematic = desc.forceResident && desc.useCinematicMips ? 0 : desc.cinematicMips;
    const uint64 bias = static_cast<uint64>(desc.mipBias) + cinematic;
    if (bias > 0) {
        maximum = bias < count - tail ? count - static_cast<uint32>(bias) : tail;
        if (maximum < count) {
            result.limits = result.limits | MipLimitReason::Bias;
        }
    }

    const uint32 required = count - desc.optionalMips;
    const bool optionalUsable = desc.optionalMipsAvailable && texture.residentMips >= required;
    if (!optionalUsable && maximum > required) {
        maximum = required;
        result.limits = result.limits | MipLimitReason::OptionalMips;
    }

    if (texture.failedMips != 0 && maximum >= texture.failedMips) {
        maximum = math::Max(texture.failedMips - 1, tail);
        result.limits = result.limits | MipLimitReason::Failure;
    }

    while (maximum > tail && desc.BytesFor(maximum) > temporaryBytes) {
        --maximum;
        result.limits = result.limits | MipLimitReason::TemporaryLimit;
    }

    result.maxMips = maximum;
    result.minMips = tail;
    if (desc.streamedMips > 0) {
        const uint32 streamed = math::Min(static_cast<uint32>(desc.streamedMips), count);
        result.minMips = math::Clamp(count - streamed, tail, maximum);
    }
}

} // namespace

void ResidencyPlanner::PlanTexture(PlannedTexture& texture) const noexcept {
    const StreamingTextureDesc& desc = texture.desc;
    TextureResidency result;
    result.residentMips = texture.residentMips;
    result.requestedMips = texture.requestedMips;
    PlanMipRange(texture, cycleSettings_.temporaryBytes, result);

    double hiddenSize = texture.hiddenSize;
    double visibleSize = texture.visibleSize;
    // mip 수 M의 긴 변은 2^(M − 1) texel이다.
    const double largestSize = static_cast<double>(1ull << (result.maxMips - 1));
    if (hiddenSize < detail::FullMipsSize && visibleSize < detail::FullMipsSize &&
        (hiddenSize > 0.0 || visibleSize > 0.0)) {
        const double wanted = math::Max(hiddenSize, visibleSize);
        result.looksLowResolution =
            math::Max(wanted, largestSize) >= largestSize * (desc.assetScale * LowResolutionRatio);
        hiddenSize *= desc.assetScale;
        visibleSize *= desc.assetScale;
    }

    // 기록을 만들지 않는 쓰임(후처리, 데칼, UI)과, 관찰 지점이 잠깐 없을 때는 요구 크기를 모른다.
    // 그린 신호로만 정한다. 계산 도중에 더한 기록이 있으면 다음 계산이 크기를 안다.
    const bool usesAdded = texture.usesAddedCycle == cycle_;
    const bool sizeUnknown = texture.useCount == 0
                                 ? !usesAdded
                                 : drawnFramesKnown_ && hiddenSize == 0.0 && visibleSize == 0.0;
    if (sizeUnknown) {
        const uint64 sinceDrawn =
            drawnFramesKnown_ ? detail::FramesSince(texture.usedFrame, confirmedFrame_) : 0;
        // 마지막 기록을 지운 직후의 그린 신호는 그 기록의 것일 수 있다. 창이 지난 뒤의 것만 센다.
        const bool drawnByOthers =
            texture.useCount > 0 || !drawnFramesKnown_ || !texture.usesRemoved ||
            (texture.usedFrame > texture.usesRemovedFrame &&
             texture.usedFrame - texture.usesRemovedFrame > cycleSettings_.unknownVisibleFrames);
        if (drawnByOthers && sinceDrawn <= cycleSettings_.unknownKeepFrames) {
            result.unknownUse = true;
            hiddenSize = largestSize;
            visibleSize = sinceDrawn <= cycleSettings_.unknownVisibleFrames ? largestSize : 0.0;
        }
    }

    if (desc.forceResident) {
        hiddenSize = detail::FullMipsSize;
    }

    texture.forcedFull = hiddenSize >= detail::FullMipsSize || visibleSize >= detail::FullMipsSize;
    result.visibleMips = detail::MipsForSize(visibleSize, result.minMips, result.maxMips);
    const uint32 fullHiddenMips = detail::MipsForSize(hiddenSize, result.minMips, result.maxMips);
    if (desc.terrain || texture.forcedFull || result.looksLowResolution) {
        result.hiddenMips = fullHiddenMips;
        texture.missingMips = 0;
    } else {
        result.hiddenMips = detail::MipsForSize(hiddenSize * cycleSettings_.hiddenScale,
                                                result.minMips, result.maxMips);
        // 숨은 축소로 이미 양보한 mip이다. 예산이 모자랄 때 이만큼은 먼저 넘어간다.
        const uint32 kept = math::Max(result.visibleMips, result.hiddenMips);
        texture.missingMips = fullHiddenMips > kept ? fullHiddenMips - kept : 0;
    }

    // 새 기록의 크기를 알 때까지 지금 있는 것(올리는 중이면 그 목표)을 지킨다.
    const uint32 held = math::Min(texture.requestedMips, result.maxMips);
    if (usesAdded && held > math::Max(result.visibleMips, result.hiddenMips)) {
        result.visibleMips = held;
        texture.missingMips = 0;
    }

    result.idealMips = math::Max(result.visibleMips, result.hiddenMips);
    result.budgetedMips = result.idealMips;
    texture.result = result;
}

} // namespace rocks::streaming
