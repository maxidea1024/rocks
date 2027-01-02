#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Font/Font.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// ScreenCanvasComponent가 그리는 글자의 모양이다(UE AHUD::DrawText의 인자). C++는
// ScreenTextOptions를 쓴다.
//
// 사용 예(Sparks):
//   DrawText("Target", at, ScreenTextStyle(Scale: 1.5, CenterX: true, Shadow: true));
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenTextStyle {
    ROCKS_GENERATED_BODY()

    explicit ScreenTextStyle(Allocator& allocator) noexcept : font(allocator), typeface(allocator) {
    }

    // 비우면 게임의 기본 글꼴이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) SoftObjectRef<Font> font;
    // 글꼴 안의 굵기 이름이다("Bold"). 비우면 Regular다. 이름은 프로세스가 끝날 때까지 남으므로
    // 프레임마다 새로 지어내지 않는다.
    ROCKS_PROPERTY(Transient, ScriptWritable) String typeface;
    // 96 DPI 포인트다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float size = 10.0f;
    // 크기에 곱한다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float scale = 1.0f;
    // 1/1000 em 자간이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) int32 letterSpacing = 0;
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "Tint")
    LinearColor color{1.0f, 1.0f, 1.0f, 1.0f};
    // 자리가 글자의 왼쪽 위가 아니라 가운데다.
    ROCKS_PROPERTY(Transient, ScriptWritable) bool centerX = false;
    ROCKS_PROPERTY(Transient, ScriptWritable) bool centerY = false;
    // 그림자다. 거리는 픽셀이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) bool shadow = false;
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec2 shadowOffset { 1.0f, 1.0f };
    ROCKS_PROPERTY(Transient, ScriptWritable) LinearColor shadowColor { 0.0f, 0.0f, 0.0f, 1.0f };
    // 외곽선의 두께다. 0이면 없다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float outlineSize = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptWritable) LinearColor outlineColor { 0.0f, 0.0f, 0.0f, 1.0f };
    // 이 폭(픽셀)에서 줄을 바꾼다. 0이면 바꾸지 않는다.
    ROCKS_PROPERTY(Transient, ScriptWritable) float wrapWidth = 0.0f;
};

} // namespace rocks
