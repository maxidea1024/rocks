#pragma once

#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>

namespace rocks {

// 월드 자리를 화면으로 옮긴 결과다(ScreenCanvas::Project, ScreenCanvasComponent::Project).
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenPoint {
    ROCKS_GENERATED_BODY()

    // 플레이어 화면의 왼쪽 위에서 잰 픽셀이다. 화면 밖일 수 있다. inFront가 거짓이면 0이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec2 position {};
    // 카메라 앞인지다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool inFront = false;
};

} // namespace rocks
