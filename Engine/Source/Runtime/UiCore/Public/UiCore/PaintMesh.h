#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Math/Color.h>
#include <UiCore/PaintBlend.h>

namespace rocks::ui {

// PaintList::TryAddMesh가 그리는 삼각형들의 모양이다(Docs/Design/ScreenCanvas 5.3절).
//
// 사용 예(점마다 색이 다른 그림 없는 삼각형):
//   const PaintPoint points[] = {{.position = {0, 0}, .color = red},
//                                {.position = {40, 0}, .color = green},
//                                {.position = {20, 30}, .color = blue}};
//   (void)list.TryAddMesh(geometry, points, {}, layer);
struct PaintMesh {
    // 텍스처다. 점의 uv로 읽는다. 비우면 색만 그린다.
    SlotHandle resource{};
    // 머티리얼이다. resource와 함께 줄 수 없고, 자기 블렌드로 그리므로 blend는 Translucent여야
    // 한다.
    SlotHandle material{};
    // 점의 색에 곱한다.
    LinearColor color{1, 1, 1, 1};
    PaintBlend blend = PaintBlend::Translucent;
};

} // namespace rocks::ui
