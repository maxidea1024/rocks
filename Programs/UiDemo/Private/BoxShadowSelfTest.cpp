#include "BoxShadowSelfTest.h"

#include "DemoCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/Frame.h>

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

// 모양 그림자 견본(45.6절): 흰 원(지름 24, 왼쪽 위 (36, 12), 중심 (48, 24))을 Content 그림자
// offset (0, 10)·blur 8(σ 4)로 감싼다. 그림자 원의 중심은 (48, 34)이고 아래 끝은 y = 46이다.
// 배율 2 견본은 같은 장면을 배치 배율 2로 그린다(좌표 모두 두 배).
constexpr int ContentShadowPixelsFailed = 299;
constexpr float ContentDiameter = 24;
constexpr Vec2 ContentOrigin{36, 12};
const BoxShadow ContentProbe{
    .offset = {0, 10}, .blur = 8, .color = ColorRef::Specified({0, 0, 0, 1})};
// 원 안(자식 그대로 흰색)·원 아래 그림자 안·흐려지는 곳·3σ 밖 행이다(가운데 열).
constexpr uint32 ContentInsideRow = 24;
constexpr uint32 ContentCoveredRow = 41;
constexpr uint32 ContentFadingRow = 50;
constexpr uint32 ContentFarRow = 62;
// 그림자 원을 감싼 정사각형의 아래 왼쪽 구석(원 밖 3.6)이다. 상자 그림자면 가운데만큼 어둡다.
constexpr uint32 ContentCornerColumn = 37;
constexpr uint32 ContentCornerRow = 45;
// 자식 흰색 판정·구석이 가운데보다 옅은 비율이다.
constexpr int ContentWhiteMin = 250;
constexpr int ContentCornerMaxPercent = 50;
constexpr int PercentScale = 100;

// 화면 (x, y)(배율 1 좌표)의 빨강이 바탕보다 어두워진 양이다.
struct ContentSamples {
    int inside = 0;
    int covered = 0;
    int fading = 0;
    int far = 0;
    int corner = 0;
    int center = 0;
};

// 배치 배율 scale로 모양 그림자 견본을 SurfaceRecorder·실제 장치로 그려 samples에 담는다.
// 실패하면 단계 이름을 돌려준다(성공은 빈 값).
StringView MeasureContentShadow(Allocator& allocator, UiRenderer& renderer, uint32 scale,
                                ContentSamples& samples) noexcept {
    const auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
    const auto box = SharedPtr<ShadowBox>::TryMake(allocator, allocator);
    if (!content || !box ||
        !content.Value()->Construct({.brush = Brush::RoundedBox({1, 1, 1, 1}, ContentDiameter / 2),
                                     .desiredSize = Vec2{ContentDiameter, ContentDiameter}}) ||
        !box.Value()->Construct(
            {.content = content.Value(), .shadow = ContentProbe, .shape = ShadowShape::Content})) {
        return "build";
    }

    const float factor = static_cast<float>(scale);
    if (!box.Value()->Prepass(factor) ||
        !box.Value()->Arrange(Geometry::Root(
            {ContentDiameter, ContentDiameter},
            {factor, 0, 0, factor, ContentOrigin.x * factor, ContentOrigin.y * factor}))) {
        return "layout";
    }

    const uint32 width = ShadowTargetWidth * scale;
    const uint32 height = ShadowTargetHeight * scale;
    auto target = renderer.CreateRenderTarget(width, height, UiTextureSampling::Image);
    if (!target) {
        return "render target";
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    SurfaceRecorder recorder(allocator, renderer);
    UiDrawBuffer buffer(allocator);
    const SharedPtr<Element> tree = box.Value();
    if (!recorder.Record(tree, 1, width, height, buffer)) {
        return "record surfaces";
    }

    PaintList list(allocator);
    DrawBatch batch(allocator);
    if (!box.Value()->Paint(list, 0) || !batch.Build(list)) {
        return "paint";
    }

    // 그림자 상자와 원(자식) 둘이어야 한다(표면이 없으면 그림자를 빼고 그린다).
    if (list.Boxes().Size() != 2 || list.Boxes()[0].resource != box.Value()->ManagedSurface()) {
        return "the content shadow has no surface";
    }

    Array<uint8> rgba(allocator);
    if (!DrawAndCapture(renderer, buffer, target.Value(), width, height, ShadowClear, batch,
                        rgba) ||
        rgba.Size() != static_cast<usize>(width) * height * ShadowRgbaBytes) {
        return "draw and capture";
    }

    const Span<const uint8> pixels = rgba.View();
    const auto red = [&](uint32 x, uint32 y) noexcept {
        return static_cast<int>(
            pixels[(static_cast<usize>(y * scale) * width + x * scale) * ShadowRgbaBytes]);
    };
    const int clear = red(0, 0);
    samples.inside = red(ShadowColumn, ContentInsideRow);
    samples.covered = clear - red(ShadowColumn, ContentCoveredRow);
    samples.fading = clear - red(ShadowColumn, ContentFadingRow);
    samples.far = clear - red(ShadowColumn, ContentFarRow);
    samples.corner = clear - red(ContentCornerColumn, ContentCornerRow);
    samples.center = clear - red(ShadowColumn, ContentCornerRow);
    return {};
}

} // namespace

int VerifyContentShadowPixels(Allocator& allocator, UiRenderer& renderer) noexcept {
    const auto fail = [](uint32 scale, StringView step) noexcept {
        Log::Error(LogBoxShadowSelfTest,
                   "Content shadow pixel self-test failed at scale {Scale}: {Step}", scale, step);
        return ContentShadowPixelsFailed;
    };

    constexpr uint32 Scales[] = {1, 2};
    for (const uint32 scale : Scales) {
        ContentSamples samples;
        if (const StringView step = MeasureContentShadow(allocator, renderer, scale, samples);
            !step.IsEmpty()) {
            return fail(scale, step);
        }

        Log::Info(LogBoxShadowSelfTest,
                  "Content shadow at scale {Scale}: inside red {Inside}, covered {Covered}, fading "
                  "{Fading}, far {Far}, corner {Corner} against center {Center}",
                  scale, samples.inside, samples.covered, samples.fading, samples.far,
                  samples.corner, samples.center);
        // 자식은 창에 그대로 그려진다(그림자가 자식을 덮거나 대신하지 않는다).
        if (samples.inside < ContentWhiteMin) {
            return fail(scale, "the content is not drawn over its shadow");
        }

        if (samples.covered < CoveredMinDarkening ||
            !(samples.covered > samples.fading && samples.fading > samples.far)) {
            return fail(scale, "the content shadow does not fade away from its shape");
        }

        if (samples.far < 0 || samples.far > FarMaxDarkening) {
            return fail(scale, "the content shadow reaches beyond three sigma");
        }

        // 원 모양이다: 감싼 정사각형 구석은 같은 행 가운데보다 훨씬 옅다.
        if (samples.corner * PercentScale > samples.center * ContentCornerMaxPercent) {
            return fail(scale, "the content shadow does not follow the content shape");
        }
    }

    return 0;
}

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
