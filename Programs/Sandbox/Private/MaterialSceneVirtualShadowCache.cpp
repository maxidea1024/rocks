#include "MaterialSceneVirtualShadowCache.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_cache_scene {

constexpr uint32 SourceChannels = 4;
constexpr uint32 Channels = 3;
// 이웃의 범위를 넓히는 비율과, 어두운 화소의 반올림을 받는 값(가장 밝은 값의 비율)이다.
constexpr float RangeSlack = 0.05f;
constexpr float DarkSlack = 0.005f;
// 화소가 바뀐 것으로 보는 차이(가장 밝은 값의 비율)와, 그런 화소의 하한이다.
constexpr float VisibleChange = 0.02f;
constexpr uint32 MinimumChangedPixels = 8;

constexpr bool IsInside(int32 x, int32 y) noexcept {
    return x >= 0 && y >= 0 && x < VirtualShadowCacheSceneSize.x &&
           y < VirtualShadowCacheSceneSize.y;
}

// image의 (x, y)가 other의 이웃 범위에서 벗어난 만큼이다. 그 안이면 0이다.
float Outside(const VirtualShadowCacheImage& image, const VirtualShadowCacheImage& other, int32 x,
              int32 y, float dark) noexcept {
    float result = 0.0f;
    for (uint32 channel = 0; channel < Channels; ++channel) {
        float low = other.At(x, y, channel);
        float high = low;
        for (int32 row = y - 1; row <= y + 1; ++row) {
            for (int32 column = x - 1; column <= x + 1; ++column) {
                if (IsInside(column, row)) {
                    const float value = other.At(column, row, channel);
                    low = math::Min(low, value);
                    high = math::Max(high, value);
                }
            }
        }

        const float value = image.At(x, y, channel);
        const float slack = high * RangeSlack + dark;
        result = math::Max(result, math::Max(low - slack - value, value - high - slack));
    }

    return result;
}

} // namespace virtual_shadow_cache_scene

const char* VirtualShadowCachePartName(VirtualShadowCachePart part) noexcept {
    return part == VirtualShadowCachePart::Rigid ? "rigid" : "mixed";
}

render::RendererSystemSettings VirtualShadowCacheSettings(bool cache, bool occlusion) noexcept {
    render::RendererSystemSettings settings;
    settings.virtualShadows = PlainVirtualShadowSettings();
    settings.virtualShadows.enabled = true;
    settings.virtualShadows.cache = cache;
    settings.virtualShadows.occlusion = occlusion;
    // page가 올라오기 전에 그린 정적 페이지는 캐시를 켠 쪽에만 성기게 남는다. 기본으로 꺼 둔 이
    // 설정을 켜야 두 그림이 같아진다(4.5절). 고치는 창이 풀을 한 바퀴 도는 데 8프레임이
    // 걸린다(9.6절). 기본 풀이면 32프레임이다.
    settings.virtualShadows.invalidateOnLodDelta = true;
    settings.virtualShadows.maxPages = render::VirtualShadowMinPages;
    return settings;
}

bool VirtualShadowCacheImage::Load(const Array<uint8>& pixels) noexcept {
    using namespace virtual_shadow_cache_scene;
    const usize count = static_cast<usize>(VirtualShadowCacheSceneSize.x) *
                        static_cast<usize>(VirtualShadowCacheSceneSize.y);
    if (pixels.Size() != count * SourceChannels * sizeof(uint16) ||
        !values_.TryResize(count * Channels)) {
        values_.Clear();
        return false;
    }

    peak_ = 0.0f;
    for (usize pixel = 0; pixel < count; ++pixel) {
        uint16 source[SourceChannels];
        platform::MemoryCopy(source, pixels.Data() + pixel * sizeof(source), sizeof(source));
        for (uint32 channel = 0; channel < Channels; ++channel) {
            const float value = platform::PlatformMath::HalfToFloat(source[channel]);
            if (!platform::PlatformMath::IsFinite(value)) {
                values_.Clear();
                return false;
            }

            values_[pixel * Channels + channel] = value;
            peak_ = math::Max(peak_, value);
        }
    }

    return true;
}

float VirtualShadowCacheImage::At(int32 x, int32 y, uint32 channel) const noexcept {
    const usize pixel = static_cast<usize>(y) * static_cast<usize>(VirtualShadowCacheSceneSize.x) +
                        static_cast<usize>(x);
    return values_[pixel * virtual_shadow_cache_scene::Channels + channel];
}

VirtualShadowCacheDifference
CompareVirtualShadowCacheImages(const VirtualShadowCacheImage& left,
                                const VirtualShadowCacheImage& right) noexcept {
    using namespace virtual_shadow_cache_scene;
    VirtualShadowCacheDifference result;
    const float peak = math::Max(left.Peak(), right.Peak());
    if (peak <= 0.0f) {
        // 둘 다 까맣다.
        return result;
    }

    const float dark = peak * DarkSlack;
    for (int32 y = 0; y < VirtualShadowCacheSceneSize.y; ++y) {
        for (int32 x = 0; x < VirtualShadowCacheSceneSize.x; ++x) {
            const float difference =
                math::Max(Outside(left, right, x, y, dark), Outside(right, left, x, y, dark)) /
                peak;
            result.pixels += difference > 0.0f ? 1u : 0u;
            if (difference > result.largest) {
                result.largest = difference;
                result.worst = IntVec2(x, y);
            }
        }
    }

    return result;
}

bool ChangesVirtualShadowCacheImage(const VirtualShadowCacheImage& before,
                                    const VirtualShadowCacheImage& after) noexcept {
    using namespace virtual_shadow_cache_scene;
    const float threshold = math::Max(before.Peak(), after.Peak()) * VisibleChange;
    uint32 changed = 0;
    for (int32 y = 0; y < VirtualShadowCacheSceneSize.y; ++y) {
        for (int32 x = 0; x < VirtualShadowCacheSceneSize.x; ++x) {
            float difference = 0.0f;
            for (uint32 channel = 0; channel < Channels; ++channel) {
                difference = math::Max(
                    difference, math::Abs(before.At(x, y, channel) - after.At(x, y, channel)));
            }

            changed += difference > threshold ? 1u : 0u;
        }
    }

    return changed >= MinimumChangedPixels;
}

} // namespace sandbox
