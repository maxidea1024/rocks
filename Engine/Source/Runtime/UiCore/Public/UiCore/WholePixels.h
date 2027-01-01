#pragma once

#include <Core/Math/MathUtility.h>
#include <UiCore/Geometry.h>

namespace rocks::ui {

// 가로로 긋는 선의 두께를 화면 픽셀의 정수로 맞춘다. 0보다 크면 적어도 1 픽셀이다(UE
// ISlateTextLineHighlighter). 1보다 얇은 선은 놓인 자리에 따라 위아래가 같은 픽셀에 맞춰져
// 사라지고, 정수가 아닌 선은 스크롤할 때마다 두께가 바뀐다(Docs/Design/UiToolkit 27.8d절).
//   - geometry: 선을 그릴 요소의 자리다. 그 세로 축 배율로 잰다.
//   - thickness: geometry 로컬 단위다. 0 이하면(선 없음) 그대로 돌려준다.
//   - 반환: 로컬 단위의 두께다. 변환이 퇴화했으면 thickness 그대로다.
//
// 사용 예(아래 끝의 밑줄):
//   const float line = WholePixels(geometry, style.underlineThickness);
//   const Geometry at = geometry.MakeChild({width, line}, {1, 0, 0, 1, 0, height - line}, {}, {});
inline float WholePixels(const Geometry& geometry, float thickness) noexcept {
    const AffineTransform2D& render = geometry.render;
    const float scale = math::Sqrt(render.m01 * render.m01 + render.m11 * render.m11);
    if (!(scale > 0) || !(thickness > 0)) {
        return thickness;
    }

    return math::Max(1.0f, math::Floor(thickness * scale + 0.5f)) / scale;
}

} // namespace rocks::ui
