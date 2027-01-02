#pragma once

#include <UiCore/PaintPoint.h>

namespace rocks {

// ScreenCanvas가 그리는 삼각형의 점이다(UE FCanvasUVTri의 점 하나). position은 픽셀, color는 그림에
// 곱하는 색, uv는 그림에서 읽는 자리다(왼쪽 위가 0, 오른쪽 아래가 1).
//
// 사용 예:
//   const ScreenVertex fan[] = {{.position = {100, 100}, .uv = {0.5f, 0.0f}},
//                               {.position = {140, 180}, .uv = {1.0f, 1.0f}},
//                               {.position = {60, 180}, .uv = {0.0f, 1.0f}}};
//   canvas.DrawTriangles(icon, fan);
using ScreenVertex = ui::PaintPoint;

} // namespace rocks
