#pragma once

#include "OneEuroSettings.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 회전 하나의 필터다(Docs/Design/PoseRetarget 4.3절 — UE FOneEuroQuatFilter). 회전의 차이는 축에
// 각의 절반을 곱한 벡터로 다룬다.
class ROCKS_POSERETARGET_API OneEuroRotationFilter {
public:
    void Forget() noexcept {
        *this = {};
    }

    // 다음 회전을 넣고 거른 회전을 준다. 처음 회전은 그대로 준다. deltaSeconds가 0이면 기억을
    // 바꾸지 않고 앞의 회전을 준다. 앞의 회전이 없으면 rotation이다.
    Quatd Update(const Quatd& rotation, double deltaSeconds,
                 const OneEuroSettings& settings) noexcept;

private:
    bool isStarted_ = false;
    Quatd filtered_ = Quatd::Identity();
    Quatd raw_ = Quatd::Identity();
    // 각속도의 절반이다(라디안/초).
    Vec3d halfSpeed_ = Vec3d::Zero();
};

} // namespace rocks
