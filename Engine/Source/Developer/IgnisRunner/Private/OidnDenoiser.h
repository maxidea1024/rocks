#pragma once

#include "BakeDenoiser.h"
#include "OidnFilterPool.h"

namespace rocks::ignis {

// Intel Open Image Denoise의 RTLightmap 필터로 잡음을 줄인다(Docs/Design/Ignis 14.15.6절 — UE GPU
// Lightmass DenoiseRawData·DenoiseSkyBentNormal).
//
// 색은 √를 씌워 거르고 제곱하고, 방향은 그대로, 하늘 가림은 부호를 남긴 √로 거른다. 덮이지 않은
// texel은 이웃 값으로 채워 넣되 결과는 덮인 texel에만 쓴다. 그림은 64의 배수로 키우며 남는 곳에는
// 가장자리 값을 넣는다.
class OidnDenoiser final : public BakeDenoiser {
public:
    // budget은 이 객체보다 오래 살아야 한다.
    OidnDenoiser(BakeMemoryBudget& budget, Allocator& allocator) noexcept
        : pool_(budget, allocator) {
    }

    // 이 CPU에서 돌 수 있는지다.
    static bool IsSupported() noexcept;

    StringView Identity() const noexcept override;
    Result<uint32> PrepareBatch(const BakeDenoiseBatch& batch) noexcept override;
    ErrorCode Denoise(const BakeDenoiseImage& image, BakeWorkSplitter& splitter,
                      Allocator& scratch) noexcept override;

    void ReleaseBatch() noexcept override {
        pool_.Release();
    }

private:
    OidnFilterPool pool_;
};

} // namespace rocks::ignis
