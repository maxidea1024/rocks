#include "MaterialScenePathAdaptive.h"

#include <Platform/Memory.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr usize AdaptivePixelBytes = 8;
constexpr float AdaptiveThreshold = 0.01f;
constexpr float AdaptiveStoppedThreshold = 1000.0f;
// 잡음이 있는 픽셀은 화면의 1/4을 넘고, 쉰 것과 이어 쏜 것은 저마다 그 1/20을 넘는다.
constexpr usize AdaptiveNoisyShare = 4;
constexpr usize AdaptiveShare = 20;

bool PixelChanges(const Array<uint8>& before, const Array<uint8>& after, usize pixel) noexcept {
    const usize offset = pixel * AdaptivePixelBytes;
    return !platform::MemoryEquals(before.Data() + offset, after.Data() + offset,
                                   AdaptivePixelBytes);
}

} // namespace

bool PathSceneIsAdaptive(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::Adaptive ||
           content == PathTracingSceneContent::AdaptiveStopped;
}

float PathAdaptiveThreshold(PathTracingSceneContent content) noexcept {
    return content == PathTracingSceneContent::AdaptiveStopped ? AdaptiveStoppedThreshold
                                                               : AdaptiveThreshold;
}

void CheckPathAdaptive(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                       PathTracingSceneCheckFn check) noexcept {
    const Array<uint8>& first = run.Of(PathTracingSceneImage::First);
    const Array<uint8>& eighth = run.Of(PathTracingSceneImage::Eighth);
    const Array<uint8>& full = run.Of(PathTracingSceneImage::Full);
    const usize pixels = full.Size() / AdaptivePixelBytes;
    // 하늘만 보이는 픽셀은 쏘아도 바뀌지 않으므로 세지 않는다.
    usize noisy = 0;
    usize continued = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        const bool changes = PixelChanges(first, eighth, pixel);
        noisy += changes ? 1u : 0u;
        continued += changes && PixelChanges(eighth, full, pixel) ? 1u : 0u;
    }

    printf("        %llu pixels, %llu change before the eighth sample, %llu of them after it\n",
           static_cast<unsigned long long>(pixels), static_cast<unsigned long long>(noisy),
           static_cast<unsigned long long>(continued));
    check(noisy * AdaptiveNoisyShare > pixels, "scene PA pixels take the first eight samples");
    if (content == PathTracingSceneContent::AdaptiveStopped) {
        check(continued == 0, "scene PA pixels below the error threshold rest");
    } else {
        check(continued * AdaptiveShare > noisy && (noisy - continued) * AdaptiveShare > noisy,
              "scene PA smooth pixels rest while noisy pixels go on");
    }
}

} // namespace sandbox
