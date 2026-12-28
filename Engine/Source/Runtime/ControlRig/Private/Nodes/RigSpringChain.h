#pragma once

#include "RigAim.h"
#include "RigChain.h"

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

// 스프링으로 이은 사슬의 풀이다(Docs/Design/ControlRig 14.2절).
namespace rocks::rig_nodes {

struct RigSpringPoint {
    Vec3d place;
    Vec3d velocity;
    // 두 끝을 이은 선에서 벗어난 것이다(RigSpringEnds::LineAt). 앞 걸음의 것과 마지막 걸음의
    // 것이다. 보일 때는 이것을 지금의 두 끝에 붙인다. 자리를 그대로 보이면 걸음을 기다리는 1/60초
    // 동안 달리는 몸이 사이의 점을 두고 간다.
    Vec3d offsetBefore;
    Vec3d offset;
};

// 요소마다 쉬는 길이다.
struct RigSpringRest {
    double toPrevious = 0.0;
    double toRoot = 0.0;
    double toEnd = 0.0;
};

struct RigSpringTuning {
    double chainStrength = 0.0;
    double endStrength = 0.0;
    double endRatio = 0.0;
    double rootStrength = 0.0;
    double rootRatio = 0.0;
    // 1/60초마다 줄어드는 속도의 비율이다.
    double damping = 0.0;
    bool flipsPole = false;

    // 음수를 0으로, 비율을 0에서 1로 자르고, 한 걸음에 풀 수 없을 만큼 센 스프링을 약하게 한다.
    void Limit() noexcept;
};

// 붙든 두 점과, 굽을 쪽을 정하는 점이다.
struct RigSpringEnds {
    // 두 끝을 이은 선을 고르게 나눈 자리다. lastIndex는 마지막 점의 번호다.
    Vec3d LineAt(usize index, usize lastIndex) const noexcept;

    Vec3d first;
    Vec3d last;
    Vec3d pole;
};

// 두 끝과 극이 만드는 면이다. 사슬은 이 면 안에서 극 쪽으로 굽는다. 모두 0이면 극이 두 끝을 이은 선
// 위에 있어 면이 없는 것이다. 상태에 그대로 둔다.
struct RigPolePlane {
    static RigPolePlane Of(const RigSpringEnds& ends, bool flipsPole) noexcept;

    // 두 끝의 가운데에서 굽을 쪽이다. Flip Pole이면 극의 반대쪽이다.
    Vec3d side;
    Vec3d axis;
    Vec3d center;
    bool isValid;

    // 굽을 쪽을 앞의 면에서 이 면으로 옮기는 회전이다. 두 면이 다 있어야 한다.
    Quatd TurnFrom(const RigPolePlane& previous) const noexcept;
};

// 이 요소들의 쉬는 길이를 잰다.
void MeasureSpringRest(const RigHierarchy& hierarchy, Span<const uint32> elements,
                       Span<RigSpringRest> out) noexcept;

// 점을 두 끝을 이은 축 둘레로 돌려 굽은 쪽이 극을 보게 한다. 풀기 전에 한 번 부른다. 걸음마다 다시
// 재면 굽은 쪽이 뒤집히는 순간 점이 모두 반대편으로 튄다.
void FacePole(Span<RigSpringPoint> points, const RigPolePlane& plane) noexcept;

// 1/60초를 푼다. 점은 셋 이상이다. plane은 앞 걸음의 면이고 이 걸음의 것으로 바꾼다. 이
// 걸음에 면이 없으면 그대로 둔다.
void StepSpringChain(Span<RigSpringPoint> points, Span<const RigSpringRest> rest,
                     const RigSpringTuning& tuning, const RigSpringEnds& ends,
                     RigPolePlane& plane) noexcept;

// chain.after의 자리로 회전을 정한다. keepsLengths면 뿌리부터 쉬는 길이로 자리를 다시 잇는다.
void FinishSpringChain(RigChain& chain, Span<const RigSpringRest> rest, const RigSpringEnds& ends,
                       const RigAimAxes& axes, bool keepsLengths) noexcept;

} // namespace rocks::rig_nodes
