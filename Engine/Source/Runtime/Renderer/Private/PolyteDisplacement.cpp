#include <Core/Math/MathUtility.h>
#include <Renderer/PolyteDisplacement.h>

namespace rocks::render {
namespace {

// 약해지는 두 크기가 같아도 나눌 수 있게 벌려 두는 픽셀 수다(UE UE_KINDA_SMALL_NUMBER).
constexpr float SmallestFadePixels = 1.0e-4f;

} // namespace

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

float PolyteFlatDepthOf(const RenderMaterialDisplacement& displacement) noexcept {
    const PolyteDisplacementRow row = MakePolyteDisplacementRow(displacement, 1.0f);
    if (row.fadeEnd >= PolyteNoDisplacementFade) {
        return 0.0f;
    }

    // 셰이더의 PolyteLowestDisplacement와 같은 값이다.
    const float lowest =
        math::Min(-row.center * row.magnitude, (1.0f - row.center) * row.magnitude);
    return lowest == 0.0f ? row.fadeEnd : -row.fadeEnd;
}

} // namespace rocks::render
