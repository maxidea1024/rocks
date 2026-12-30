#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <UiCore/Geometry.h>

namespace rocks::editor {

// 평면 화면의 물리 픽셀 자리를 그 요소의 UI 자리로 바꾼다(Docs/Design/MaterialEditor 12.5c절
// MED56). 요소가 픽셀 사이에 놓였어도 그림은 픽셀에 맞는다.
//
// 사용 예:
//   const MaterialFlatPixels pixels(GetGeometry());
//   (void)list.TryAddBox({.geometry = pixels.Rect({10, 10}, {64, 64}), .color = color});
class MaterialFlatPixels final {
public:
    explicit MaterialFlatPixels(const ui::Geometry& geometry) noexcept;

    // 요소의 크기(픽셀)다.
    IntVec2 Size() const noexcept;

    // UI 단위 하나의 픽셀 수다.
    float Scale() const noexcept {
        return scale_;
    }

    // 요소 왼쪽 위에서 origin만큼 떨어진 크기 size의 상자다(픽셀).
    ui::Geometry Rect(IntVec2 origin, IntVec2 size) const noexcept;

private:
    const ui::Geometry& geometry_;
    float scale_ = 1.0f;
    // 요소의 왼쪽 위를 픽셀에 맞추는 어긋남(UI 단위)이다.
    Vec2 snap_{};
};

// 배치 변환의 배율이다(UI 단위 하나의 픽셀 수).
float MaterialFlatScaleOf(const ui::Geometry& geometry) noexcept;

} // namespace rocks::editor
