#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 화면의 한 점에서 월드로 나가는 반직선이다(ScreenCanvas::Deproject,
// ScreenCanvasComponent::Deproject).
ROCKS_STRUCT(ScriptType)
struct ROCKS_SCREENCANVASBASE_API ScreenRay {
    ROCKS_GENERATED_BODY()

    // 카메라의 가까운 면 위의 시작점이다(cm).
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec3d start {};
    // 길이 1인 방향이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) Vec3d direction {};
};

} // namespace rocks
