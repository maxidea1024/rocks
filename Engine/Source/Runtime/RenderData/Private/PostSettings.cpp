#include <RenderData/PostSettings.h>

namespace rocks::render {

namespace {

// UE FLinearColor::IsAlmostBlack의 문턱(UE_DELTA — 성분 제곱)이다.
constexpr float AmbientCubemapAlmostBlackSquare = 0.00001f;

bool IsAlmostBlack(const float (&color)[3]) noexcept {
    return color[0] * color[0] < AmbientCubemapAlmostBlackSquare &&
           color[1] * color[1] < AmbientCubemapAlmostBlackSquare &&
           color[2] * color[2] < AmbientCubemapAlmostBlackSquare;
}

} // namespace

bool UpdatePostAmbientCubemap(PostSettings& settings, RenderTextureRef cubemap,
                              const float (&tintMulScale)[3], float weight) noexcept {
    if (cubemap.IsNull()) {
        return false;
    }

    // NaN은 비교가 모두 거짓이라 여기서 걸린다.
    if (!(weight > 0.0f)) {
        return true;
    }

    const float w = weight > 1.0f ? 1.0f : weight;
    const uint32 count = settings.ambientCubemapCount < PostSettings::MaxAmbientCubemaps
                             ? settings.ambientCubemapCount
                             : PostSettings::MaxAmbientCubemaps;
    bool existing = false;
    uint32 kept = 0;
    for (uint32 index = 0; index < count; ++index) {
        PostAmbientCubemap entry = settings.ambientCubemaps[index];
        if (entry.cubemap == cubemap) {
            for (uint32 channel = 0; channel < 3; ++channel) {
                entry.tintMulScale[channel] +=
                    (tintMulScale[channel] - entry.tintMulScale[channel]) * w;
            }

            existing = true;
        } else {
            for (float& channel : entry.tintMulScale) {
                channel *= 1.0f - w;
            }
        }

        if (!IsAlmostBlack(entry.tintMulScale)) {
            settings.ambientCubemaps[kept++] = entry;
        }
    }

    for (uint32 index = kept; index < PostSettings::MaxAmbientCubemaps; ++index) {
        settings.ambientCubemaps[index] = PostAmbientCubemap{};
    }

    settings.ambientCubemapCount = kept;
    if (existing) {
        return true;
    }

    PostAmbientCubemap weighted;
    weighted.cubemap = cubemap;
    for (uint32 channel = 0; channel < 3; ++channel) {
        weighted.tintMulScale[channel] = tintMulScale[channel] * w;
    }

    if (IsAlmostBlack(weighted.tintMulScale)) {
        return true;
    }

    if (kept >= PostSettings::MaxAmbientCubemaps) {
        return false;
    }

    settings.ambientCubemaps[kept] = weighted;
    settings.ambientCubemapCount = kept + 1;
    return true;
}

} // namespace rocks::render
