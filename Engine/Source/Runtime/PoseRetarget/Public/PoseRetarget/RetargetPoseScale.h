#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 원본의 크기 설정을 메시에 연결한 것이다(Docs/Design/PoseRetarget 4.4절). 기본값은 바꾸지 않는다.
struct RetargetPoseScale {
    bool IsIdentity() const noexcept {
        return factor == 1.0;
    }

    // 중심이 되는 본의 자리에서 중심을 구한다. 중심이 메시의 원점이면 쓰지 않는다.
    Vec3d PivotAt(const Vec3d& bone) const noexcept {
        return pivotBone < 0 ? Vec3d::Zero() : Vec3d(bone.x, bone.y, isPivotOnFloor ? 0.0 : bone.z);
    }

    Vec3d Scale(const Vec3d& position, const Vec3d& pivot) const noexcept {
        return pivot + (position - pivot) * factor;
    }

    Vec3d Unscale(const Vec3d& position, const Vec3d& pivot) const noexcept {
        return pivot + (position - pivot) * (1.0 / factor);
    }

    double factor = 1.0;
    // −1이면 메시의 원점이 중심이다.
    int32 pivotBone = -1;
    bool isPivotOnFloor = false;
    // 리타깃 pose에서의 중심이다.
    Vec3d restPivot = Vec3d::Zero();
};

} // namespace rocks
