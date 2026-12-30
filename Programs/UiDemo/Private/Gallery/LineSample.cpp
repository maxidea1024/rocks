#include "LineSample.h"

#include <UiCore/PaintList.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui::gallery {

namespace {

// 줄마다 두께(로컬 단위)다.
constexpr float SampleThicknesses[] = {1, 3, 8};
constexpr float SampleRowGap = 26;
constexpr float SampleLeft = 8;
constexpr float SampleTop = 12;
constexpr float SampleLength = 70;
// 안티에일리어싱 끔 줄은 오른쪽으로 띄운다.
constexpr float SampleColumnGap = 84;
constexpr float SampleDash = 6;

} // namespace

LineSample::LineSample(Allocator& allocator) noexcept : Element(allocator) {
}

Vec2 LineSample::ComputeDesiredSize(float) const noexcept {
    return LineSampleSize;
}

Result<void> LineSample::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const ThemeColors& theme = list.Theme();
    const LinearColor foreground = theme.Get(ThemeSlot::Foreground);
    Result<void> painted = Result<void>::Success();
    for (usize i = 0; painted && i < sizeof(SampleThicknesses) / sizeof(SampleThicknesses[0]);
         ++i) {
        const float y = SampleTop + SampleRowGap * static_cast<float>(i);
        for (int aa = 0; painted && aa < 2; ++aa) {
            const float x = SampleLeft + SampleColumnGap * static_cast<float>(aa);
            // 기울어진 꺾은선(완만한 꺾임 — 마이터)이다.
            const Vec2 points[] = {{x, y}, {x + SampleLength * 0.5f, y + 6}, {x + SampleLength, y}};
            painted = list.TryAddLines(
                geometry, points,
                {.color = foreground, .thickness = SampleThicknesses[i], .antialias = aa == 0},
                layer);
        }
    }

    // 점선과 날카로운 꺾임(나눔), 삼각형 채움이다.
    const float x = SampleLeft + SampleColumnGap * 2;
    const Vec2 dashed[] = {{x, SampleTop}, {x + SampleLength, SampleTop}};
    const Vec2 sharp[] = {{x, SampleTop + SampleRowGap},
                          {x + SampleLength * 0.5f, SampleTop + SampleRowGap + 14},
                          {x + SampleLength, SampleTop + SampleRowGap}};
    const Vec2 triangle[] = {{x, SampleTop + SampleRowGap * 2 + 12},
                             {x + SampleLength, SampleTop + SampleRowGap * 2 + 12},
                             {x + SampleLength * 0.5f, SampleTop + SampleRowGap * 2 - 4}};
    if (painted) {
        painted = list.TryAddLines(
            geometry, dashed,
            {.color = theme.Get(ThemeSlot::AccentBlue), .thickness = 2, .dashLength = SampleDash},
            layer);
    }

    if (painted) {
        painted = list.TryAddLines(
            geometry, sharp, {.color = theme.Get(ThemeSlot::AccentOrange), .thickness = 3}, layer);
    }

    if (painted) {
        painted =
            list.TryAddTriangles(geometry, triangle, theme.Get(ThemeSlot::AccentGreen), layer);
    }

    return painted;
}

} // namespace rocks::ui::gallery
