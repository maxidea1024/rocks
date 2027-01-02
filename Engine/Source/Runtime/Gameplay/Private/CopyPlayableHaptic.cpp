#include "CopyPlayableHaptic.h"

namespace rocks::detail {

Result<SharedPtr<input::HapticEffect>> CopyPlayableHaptic(const input::HapticEffect& effect,
                                                          Allocator& allocator) noexcept {
    using Copied = Result<SharedPtr<input::HapticEffect>>;
    bool valid = !(effect.id == Guid{});
    for (const input::HapticChannel& channel : effect.channels) {
        valid = valid && channel.curveAsset == NoCurveAssetSlot;
    }

    if (!valid) {
        return Copied::Failure(ErrorCode::InvalidArgument);
    }

    auto copy = SharedPtr<input::HapticEffect>::TryMake(allocator, allocator);
    if (!copy) {
        return copy;
    }

    if (auto filled = copy.Value()->TryCopyFrom(effect); !filled) {
        return Copied::Failure(filled.Error());
    }

    return copy;
}

} // namespace rocks::detail
