#pragma once

#include "BakeDenoiser.h"

namespace rocks::ignis {

// 이웃보다 훨씬 밝은 texel만 고친다(RemoveLightmapFireflies).
class FireflyDenoiser final : public BakeDenoiser {
public:
    StringView Identity() const noexcept override;
    Result<uint32> PrepareBatch(const BakeDenoiseBatch& batch) noexcept override {
        return Result<uint32>::Success(uint32{batch.parallel});
    }

    ErrorCode Denoise(const BakeDenoiseImage& image, BakeWorkSplitter& splitter,
                      Allocator& scratch) noexcept override;
};

} // namespace rocks::ignis
