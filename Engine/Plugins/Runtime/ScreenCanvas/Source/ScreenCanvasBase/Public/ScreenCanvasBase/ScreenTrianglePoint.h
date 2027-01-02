#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>

namespace rocks {

// ScreenCanvasComponent가 그리는 삼각형의 점이다(UE FCanvasUVTri의 점 하나). C++는 ScreenVertex를
// 쓴다.
//
// 사용 예(Sparks):
//   FillTriangles([ScreenTrianglePoint(Position: vec2(100.0, 100.0)),
//                  ScreenTrianglePoint(Position: vec2(140.0, 180.0)),
//                  ScreenTrianglePoint(Position: vec2(60.0, 180.0))], ScreenBlend.Translucent);
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenTrianglePoint {
    ROCKS_GENERATED_BODY()

    // 픽셀이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec2 position {};
    // 그림에서 읽는 자리다. 왼쪽 위가 0, 오른쪽 아래가 1이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec2 uv {};
    // 그림에 곱하는 색이다.
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "Tint")
    LinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
};

} // namespace rocks
