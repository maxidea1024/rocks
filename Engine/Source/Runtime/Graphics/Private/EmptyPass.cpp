#include <Graphics/EmptyPass.h>

namespace rocks::graphics {

Result<void> CheckEmptyPass(const DeviceLimits& limits, const PassExtent& extent,
                            bool hasAttachments, const char*& detail) noexcept {
    if (extent.IsZero()) {
        return Result<void>::Success();
    }

    if (hasAttachments) {
        detail = "a pass with attachments cannot have an empty extent";
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (extent.width == 0 || extent.height == 0) {
        detail = "one side of the empty extent is zero";
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (limits.emptyPassExtent == 0) {
        detail = "the device cannot rasterize without render targets";
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (extent.width > limits.emptyPassExtent || extent.height > limits.emptyPassExtent) {
        detail = "the empty extent is larger than the device supports";
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

} // namespace rocks::graphics
