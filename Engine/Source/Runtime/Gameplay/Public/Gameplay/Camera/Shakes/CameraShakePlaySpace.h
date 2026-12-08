#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// camera shake 오프셋을 거는 공간이다(UE ECameraShakePlaySpace — Docs/Design/EngineRuntime
// 37.8.3절). CameraLocal은 카메라 축, World는 월드 축, UserDefined는 시작 때 준 회전의 축이다.
ROCKS_ENUM()
enum class CameraShakePlaySpace : uint8 {
    CameraLocal,
    World,
    UserDefined
};

} // namespace rocks
