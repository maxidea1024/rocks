#pragma once

#include "BakeDenoiser.h"

namespace rocks::ignis {

// 값을 그대로 둔다(LightBakeDenoiseMode::None).
class NoDenoiser final : public BakeDenoiser {
public:
    StringView Identity() const noexcept override {
        return "none";
    }

    Result<uint32> PrepareBatch(const BakeDenoiseBatch& batch) noexcept override {
        return Result<uint32>::Success(uint32{batch.parallel});
    }

    ErrorCode Denoise(const BakeDenoiseImage&, BakeWorkSplitter&, Allocator&) noexcept override {
        return ErrorCode::None;
    }
};

} // namespace rocks::ignis
