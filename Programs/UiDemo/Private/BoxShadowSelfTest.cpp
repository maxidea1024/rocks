#include "BoxShadowSelfTest.h"

#include "DemoCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogBoxShadowSelfTest{"UiDemo.BoxShadowSelfTest"};
constexpr int BoxShadowPixelsFailed = 298;
constexpr uint32 ShadowTargetWidth = 96;
constexpr uint32 ShadowTargetHeight = 72;
constexpr usize ShadowRgbaBytes = 4;
// 밝은 바탕에 검정 그림자다(어두워진 양이 덮임이다).
constexpr LinearColor ShadowClear{0.5f, 0.5f, 0.5f, 1};
// 두 견본 모두 원래 상자 (24, 12)–(72, 36)·반경 6이고, 가운데 열을 읽는다.
constexpr Vec4 ShadowSourceRect{24, 12, 48, 24};
constexpr Vec4 ShadowProbeRadii{6, 6, 6, 6};
constexpr uint32 ShadowColumn = 48;
// 견본 1: offset (0, 6)·blur 8(σ 4). 그림자 상자 아래 변은 y = 42, 3σ 밖은 y ≥ 54다. 원래 상자
// 안(가운데)·그림자 상자 안 아래쪽(원래 상자 밖)·가장자리 근처·바깥쪽·3σ 밖 행이다.
constexpr PaintBoxShadow ShadowProbe{.offset = {0, 6}, .blur = 8, .color = {0, 0, 0, 1}};
constexpr uint32 InsideRow = 24;
constexpr uint32 CoveredRow = 38;
constexpr uint32 EdgeRow = 42;
constexpr uint32 FadingRow = 47;
constexpr uint32 FarRow = 58;
// 견본 2: offset (0, 10)·spread −4·blur 4(σ 2). 그림자 상자는 (28, 26)–(68, 42)이고 원래 상자와
// y 26–36에서 겹친다. 겹친 곳은 비워야 하고(음수 spread에서도 원래 상자를 되살림), 원래 상자 아래
// 그림자 상자 안은 어둡고, 3σ 밖(y ≥ 48)은 바탕이다.
constexpr PaintBoxShadow InsetProbe{
    .offset = {0, 10}, .blur = 4, .spread = -4, .color = {0, 0, 0, 1}};
constexpr uint32 InsetOverlapRow = 31;
constexpr uint32 InsetCoveredRow = 39;
constexpr uint32 InsetFarRow = 50;
// 판정 경계(0..255 byte 차이)다.
constexpr int SameAsClearMax = 2;
constexpr int CoveredMinDarkening = 40;
constexpr int FarMaxDarkening = 3;

uint8 Red(Span<const uint8> rgba, uint32 x, uint32 y) noexcept {
    return rgba[(static_cast<usize>(y) * ShadowTargetWidth + x) * ShadowRgbaBytes];
}

// shadow를 원래 상자 기준으로 그려 열 ShadowColumn의 rows 화소가 바탕보다 어두워진 양을
// darkening에 담는다. 실패하면 단계 이름을 돌려준다(성공은 빈 값).
StringView MeasureShadow(Allocator& allocator, UiRenderer& renderer, const PaintBoxShadow& shadow,
                         Span<const uint32> rows, Span<int> darkening) noexcept {
    PaintList list(allocator);
    const Geometry source = Geometry::Root({ShadowSourceRect.z, ShadowSourceRect.w},
                                           {1, 0, 0, 1, ShadowSourceRect.x, ShadowSourceRect.y});
    if (!list.TryAddBoxShadow(source, ShadowProbeRadii, shadow, 0)) {
        return "record";
    }

    DrawBatch batch(allocator);
    if (!batch.Build(list)) {
        return "batch";
    }

    auto target = renderer.CreateRenderTarget(ShadowTargetWidth, ShadowTargetHeight,
                                              UiTextureSampling::Image);
    if (!target) {
        return "render target";
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    UiDrawBuffer buffer(allocator);
    Array<uint8> rgba(allocator);
    if (!DrawAndCapture(renderer, buffer, target.Value(), ShadowTargetWidth, ShadowTargetHeight,
                        ShadowClear, batch, rgba) ||
        rgba.Size() !=
            static_cast<usize>(ShadowTargetWidth) * ShadowTargetHeight * ShadowRgbaBytes) {
        return "draw and capture";
    }

    // 바탕은 그림자가 닿지 않는 왼쪽 위 구석이다.
    const Span<const uint8> pixels = rgba.View();
    const int clear = Red(pixels, 0, 0);
    for (usize index = 0; index < rows.Size(); ++index) {
        darkening[index] = clear - static_cast<int>(Red(pixels, ShadowColumn, rows[index]));
    }

    return {};
}

bool SameAsClear(int darkening) noexcept {
    return darkening >= -SameAsClearMax && darkening <= SameAsClearMax;
}

} // namespace

int VerifyBoxShadowPixels(Allocator& allocator, UiRenderer& renderer) noexcept {
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogBoxShadowSelfTest, "Box shadow pixel self-test failed: {Step}", step);
        return BoxShadowPixelsFailed;
    };

    const uint32 rows[] = {InsideRow, CoveredRow, EdgeRow, FadingRow, FarRow};
    int values[sizeof(rows) / sizeof(rows[0])]{};
    if (const StringView step = MeasureShadow(allocator, renderer, ShadowProbe, rows, values);
        !step.IsEmpty()) {
        return fail(step);
    }

    const int inside = values[0];
    const int covered = values[1];
    const int edge = values[2];
    const int fading = values[3];
    const int far = values[4];
    Log::Info(LogBoxShadowSelfTest,
              "Box shadow darkening: inside {Inside}, covered {Covered}, edge {Edge}, fading "
              "{Fading}, far {Far}",
              inside, covered, edge, fading, far);
    if (!SameAsClear(inside)) {
        return fail("the shadow shows inside the original box");
    }

    if (covered < CoveredMinDarkening || !(covered > edge && edge > fading && fading > far)) {
        return fail("the shadow does not fade away from its edge");
    }

    if (far < 0 || far > FarMaxDarkening) {
        return fail("the shadow reaches beyond three sigma");
    }

    const uint32 insetRows[] = {InsetOverlapRow, InsetCoveredRow, InsetFarRow};
    int insetValues[sizeof(insetRows) / sizeof(insetRows[0])]{};
    if (const StringView step =
            MeasureShadow(allocator, renderer, InsetProbe, insetRows, insetValues);
        !step.IsEmpty()) {
        return fail(step);
    }

    Log::Info(LogBoxShadowSelfTest,
              "Negative spread shadow darkening: overlap {Overlap}, covered {Covered}, far {Far}",
              insetValues[0], insetValues[1], insetValues[2]);
    if (!SameAsClear(insetValues[0])) {
        return fail("a negative spread shadow shows inside the original box");
    }

    if (insetValues[1] < CoveredMinDarkening) {
        return fail("a negative spread shadow is missing below the original box");
    }

    if (insetValues[2] < 0 || insetValues[2] > FarMaxDarkening) {
        return fail("a negative spread shadow reaches beyond three sigma");
    }

    return 0;
}

} // namespace rocks::ui
