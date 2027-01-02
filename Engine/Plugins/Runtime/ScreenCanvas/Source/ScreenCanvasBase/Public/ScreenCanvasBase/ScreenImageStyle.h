#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>
#include <ScreenCanvasBase/ScreenBlend.h>

namespace rocks {

// ScreenCanvasComponent가 그리는 텍스처와 머티리얼의 모양이다(UE AHUD::DrawTexture의 인자). C++는
// ScreenImageOptions를 쓴다.
//
// 사용 예(Sparks — 가운데를 축으로 45도 돌린 그림):
//   DrawTexture(Icon, at, vec2(64.0, 64.0), ScreenImageStyle(Rotation: 45.0));
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenImageStyle {
    ROCKS_GENERATED_BODY()

    // 그림에서 쓸 부분이다. start가 end보다 크면 그 축으로 뒤집는다.
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec2 uvStart { 0.0f, 0.0f };
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec2 uvEnd { 1.0f, 1.0f };
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "Tint")
    LinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
    // 시계 방향 각도(도)와 축이다. 축은 사각형 크기에 대한 비율이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float rotation = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec2 pivot { 0.5f, 0.5f };
    // 머티리얼은 자기 블렌드로 그리므로 Translucent여야 한다.
    ROCKS_PROPERTY(Transient, ScriptWritable) ScreenBlend blend = ScreenBlend::Translucent;
};

} // namespace rocks
