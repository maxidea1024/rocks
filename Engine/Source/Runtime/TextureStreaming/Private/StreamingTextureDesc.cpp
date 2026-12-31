#include "ResidencyMath.h"

#include <Core/Math/MathUtility.h>
#include <TextureStreaming/StreamingTextureDesc.h>

namespace rocks::streaming {

uint32 StreamingTextureDesc::MipsForSize(double size) const noexcept {
    return detail::MipsForSize(size, residentTailMips, mipCount);
}

Result<void> ValidateStreamingTextureDesc(const StreamingTextureDesc& desc) noexcept {
    const bool countsValid = desc.mipCount > 0 && desc.mipCount <= MaxStreamingMips &&
                             desc.residentTailMips > 0 && desc.residentTailMips <= desc.mipCount &&
                             desc.optionalMips <= desc.mipCount - desc.residentTailMips;
    if (!countsValid || !math::IsFinite(desc.assetScale) || desc.assetScale <= 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint64 previous = 1;
    for (uint32 index = 0; index < desc.mipCount; ++index) {
        if (desc.mipBytes[index] < previous) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        previous = desc.mipBytes[index];
    }

    return Result<void>::Success();
}

} // namespace rocks::streaming
