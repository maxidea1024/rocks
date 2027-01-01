#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>

namespace rocks::editor {

// 화면 하나가 장면을 보는 시점이다. 화면을 가진 모듈이 다른 모듈에 알릴 때 쓴다(레벨 viewport,
// Tryout 게임 화면).
struct SceneViewCamera {
    Vec3d location{};
    Rotator<double> rotation{};
    // 원근의 수평 화각(도)이다.
    double fovDegrees = 90.0;
    // 직교 화면의 폭(cm)이다. 0이면 원근이다.
    double orthoWidth = 0.0;
    // 화면의 크기(물리 픽셀)다. 배치 전이면 0이다.
    IntVec2 size{};

    bool IsPerspective() const noexcept {
        return orthoWidth <= 0.0;
    }
};

} // namespace rocks::editor
