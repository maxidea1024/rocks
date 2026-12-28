#include <Core/Math/MathUtility.h>
#include <Renderer/PolyteDisplacement.h>

namespace rocks::render {
namespace {

// 약해지는 두 크기가 같아도 나눌 수 있게 벌려 두는 픽셀 수다(UE UE_KINDA_SMALL_NUMBER).
constexpr float SmallestFadePixels = 1.0e-4f;

} // namespace

PolyteDisplacementRange
PolyteDisplacementRangeOf(const RenderMaterialDisplacement& displacement) noexcept {
    const float bottom = -displacement.center * displacement.magnitude;
    const float top = (1.0f - displacement.center) * displacement.magnitude;
    return PolyteDisplacementRange{math::Min(math::Min(bottom, top), 0.0f),
                                   math::Max(math::Max(bottom, top), 0.0f)};
}

PolyteDisplacementRow MakePolyteDisplacementRow(const RenderMaterialDisplacement& displacement,
                                                float pixelsPerCentimeter) noexcept {
    PolyteDisplacementRow row;
    row.magnitude = displacement.magnitude;
    row.center = displacement.center;
    row.fadeStart = PolyteNoDisplacementFade;
    row.fadeEnd = PolyteNoDisplacementFade;
    if (displacement.fadeEndSizePixels > 0.0f) {
        const float end = math::Max(displacement.fadeEndSizePixels, SmallestFadePixels);
        const float start = math::Max(displacement.fadeStartSizePixels, end + SmallestFadePixels);
        const float pixels = PolyteDisplacementRangeOf(displacement).Reach() * pixelsPerCentimeter;
        row.fadeStart = pixels / start;
        row.fadeEnd = pixels / end;
    }

    return row;
}

} // namespace rocks::render
