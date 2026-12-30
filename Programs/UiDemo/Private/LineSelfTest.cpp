#include "LineSelfTest.h"

#include "DemoCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <UiCore/DrawBatch.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogLineSelfTest{"UiDemo.LineSelfTest"};
constexpr int LinePixelsFailed = 248;
constexpr uint32 LineTargetWidth = 64;
constexpr uint32 LineTargetHeight = 32;
constexpr usize LineRgbaBytes = 4;
constexpr LinearColor LineClear{0, 0, 0, 1};
// 판정 경계(0..255)다: 덮임 화소는 밝고, 빈 화소는 어둡고, 가장자리는 그 사이다.
constexpr uint8 LineCoveredMin = 240;
constexpr uint8 LineEmptyMax = 15;
constexpr uint8 LinePartialMin = 20;
constexpr uint8 LinePartialMax = 235;

// 흰 선(두께 4, y = 10 가운데 — 덮임 8..12, 필터까지 7..13), 흰 점선(y = 22, 대시 8),
// 빨간 삼각형((2, 26), (10, 26), (2, 31))이다.
constexpr float SolidLineY = 10;
constexpr float DashedLineY = 22;
constexpr float LineThickness = 4;
constexpr float DashLength = 8;

uint8 Channel(Span<const uint8> rgba, uint32 x, uint32 y, usize channel) noexcept {
    return rgba[(static_cast<usize>(y) * LineTargetWidth + x) * LineRgbaBytes + channel];
}

} // namespace

int VerifyLinePixels(Allocator& allocator, UiRenderer& renderer) noexcept {
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogLineSelfTest, "Line pixel self-test failed: {Step}", step);
        return LinePixelsFailed;
    };

    PaintList list(allocator);
    const Geometry geometry = Geometry::Root({LineTargetWidth, LineTargetHeight}, {});
    const Vec2 solid[] = {{8, SolidLineY}, {56, SolidLineY}};
    const Vec2 dashed[] = {{8, DashedLineY}, {56, DashedLineY}};
    const Vec2 triangle[] = {{2, 26}, {10, 26}, {2, 31}};
    if (!list.TryAddLines(geometry, solid, {.thickness = LineThickness}, 0) ||
        !list.TryAddLines(geometry, dashed, {.thickness = LineThickness, .dashLength = DashLength},
                          0) ||
        !list.TryAddTriangles(geometry, triangle, {1, 0, 0, 1}, 0)) {
        return fail("record");
    }

    DrawBatch batch(allocator);
    if (!batch.Build(list)) {
        return fail("batch");
    }

    auto target =
        renderer.CreateRenderTarget(LineTargetWidth, LineTargetHeight, UiTextureSampling::Image);
    if (!target) {
        return fail("render target");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };
    UiDrawBuffer buffer(allocator);
    Array<uint8> rgba(allocator);
    if (!DrawAndCapture(renderer, buffer, target.Value(), LineTargetWidth, LineTargetHeight,
                        LineClear, batch, rgba) ||
        rgba.Size() != static_cast<usize>(LineTargetWidth) * LineTargetHeight * LineRgbaBytes) {
        return fail("draw and capture");
    }

    const Span<const uint8> pixels = rgba.View();
    // 선 가운데 행(화소 중심 9.5 — 안쪽)·바깥 행(14.5 — 필터 밖)·가장자리 행(12.5 — 필터 안 바깥쪽,
    // 선형 덮임 약 0.16 — 타깃이 sRGB라 읽은 값은 더 밝다)이다.
    const uint8 center = Channel(pixels, 32, 9, 0);
    const uint8 outside = Channel(pixels, 32, 14, 0);
    const uint8 edge = Channel(pixels, 32, 12, 0);
    if (center < LineCoveredMin || outside > LineEmptyMax || edge < LinePartialMin ||
        edge > LinePartialMax) {
        Log::Error(LogLineSelfTest,
                   "Line coverage: center {Center}, edge {Edge}, outside {Outside}", center, edge,
                   outside);
        return fail("antialiased line coverage");
    }

    // 점선: [8, 16) 켜짐, [16, 24) 틈.
    if (Channel(pixels, 12, 21, 0) < LineCoveredMin || Channel(pixels, 20, 21, 0) > LineEmptyMax) {
        return fail("dashed line gap");
    }

    // 삼각형 안은 빨강, 밖은 바탕이다.
    if (Channel(pixels, 3, 27, 0) < LineCoveredMin || Channel(pixels, 3, 27, 1) > LineEmptyMax ||
        Channel(pixels, 12, 29, 0) > LineEmptyMax) {
        return fail("triangle fill");
    }

    return 0;
}

} // namespace rocks::ui
