#pragma once

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>

// 색 영역(사각형·스펙트럼)을 화면 픽셀 열마다 불투명한 세로 그라데이션 하나로 채운다
// (Docs/Design/UiToolkit 25.4절). 창은 부호화된 값으로 섞으므로(53.8절) 반투명 그라데이션을 겹치면
// 선택 값과 달라진다. 세로는 정점 색의 선형 보간이라 정확하고, 가로는 열 가운데의 값이다.
namespace rocks::ui {

// 열 수의 상한이다(4배 배율의 256 px 영역까지 픽셀마다 한 열이고, 그보다 크면 한 열이 넓어진다).
inline constexpr uint32 MaxColorColumns = 1024;

// geometry 폭이 화면에서 차지하는 픽셀 수(올림, 1..MaxColorColumns)다.
inline uint32 ColorColumnCount(const Geometry& geometry) noexcept {
    const float scale = math::Sqrt(geometry.render.m00 * geometry.render.m00 +
                                   geometry.render.m10 * geometry.render.m10);
    const float pixels = math::Ceil(geometry.size.x * scale);
    return static_cast<uint32>(math::Clamp(pixels, 1.0f, static_cast<float>(MaxColorColumns)));
}

// geometry를 채운다. fill(across, stops)은 열 가운데의 가로 비율 across(0..1)로 세로 스톱(위 → 아래
// — 위치와 불투명한 색)을 채운다. 오류: 기록 실패.
//
// 사용 예:
//   PaintColorColumns<2>(list, area, layer, [](float across, GradientStop (&stops)[2]) noexcept {
//       stops[0] = {0, TopColor(across)};
//       stops[1] = {1, LinearColor::Black()};
//   });
template <usize StopCount, typename Fill>
Result<void> PaintColorColumns(PaintList& list, const Geometry& geometry, int32 layer,
                               const Fill& fill) noexcept {
    const uint32 count = ColorColumnCount(geometry);
    const float width = geometry.size.x / static_cast<float>(count);
    for (uint32 column = 0; column < count; ++column) {
        GradientStop stops[StopCount];
        fill((static_cast<float>(column) + 0.5f) / static_cast<float>(count), stops);
        // 다음 열 자리까지 그리고 다음 열이 덮는다. 이웃한 두 열의 경계가 픽셀 맞춤에서 서로 다르게
        // 반올림돼도 틈이 생기지 않는다(불투명이라 겹쳐도 같다).
        const float left = width * static_cast<float>(column);
        const float right = math::Min(left + width * 2.0f, geometry.size.x);
        auto added = list.TryAddGradient(
            geometry.MakeChild({right - left, geometry.size.y}, {1, 0, 0, 1, left, 0}, {}, {}),
            stops, GradientAxis::Vertical, {}, layer);
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
