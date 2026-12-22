#include <RenderData/PostColorSettings.h>

namespace rocks::render {

namespace {

// 이보다 큰 가중은 앞의 LUT를 모두 버린다(UE LerpTo).
constexpr float FullWeight = 254.0f / 255.0f;

} // namespace

void BlendColorGradingLut(PostColorSettings& settings, RenderTextureRef texture,
                          float weight) noexcept {
    if (!(weight > 0.0f)) {
        return;
    }

    if (weight > FullWeight) {
        settings.gradingLutCount = 0;
        settings.neutralLutWeight = 0.0f;
        weight = 1.0f;
    }

    settings.neutralLutWeight *= 1.0f - weight;
    uint32 weakest = 0;
    for (uint32 index = 0; index < settings.gradingLutCount; ++index) {
        ColorGradingLut& lut = settings.gradingLuts[index];
        lut.weight *= 1.0f - weight;
        if (lut.weight < settings.gradingLuts[weakest].weight) {
            weakest = index;
        }
    }

    if (texture.IsNull()) {
        settings.neutralLutWeight += weight;
        return;
    }

    for (uint32 index = 0; index < settings.gradingLutCount; ++index) {
        if (settings.gradingLuts[index].texture == texture) {
            settings.gradingLuts[index].weight += weight;
            return;
        }
    }

    if (settings.gradingLutCount < PostColorSettings::MaxGradingLuts) {
        settings.gradingLuts[settings.gradingLutCount] = ColorGradingLut{texture, weight};
        ++settings.gradingLutCount;
    } else if (settings.gradingLuts[weakest].weight <= weight) {
        settings.gradingLuts[weakest] = ColorGradingLut{texture, weight};
    }
}

} // namespace rocks::render
