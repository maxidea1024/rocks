#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <MotionWarping/MotionWarpTargetMode.h>
#include <MotionWarpingWorld/MotionWarpOffsetSpace.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class SceneComponent;

// 구간이 끝날 때 Actor가 있을 자리다(Docs/Design/MotionWarping 2.2절 — UE FMotionWarpingTarget).
// MotionWarpingComponent::SetTarget에 준다. 구간 설정의 target과 이름으로 이어진다.
//
// 사용 예(상대의 1m 앞에 선다. 상대가 움직이면 따라간다):
//   MotionWarpTarget target;
//   target.name = names.opponent;
//   target.component = WeakObjectRef<SceneComponent>(opponentRoot);
//   target.follows = true;
//   target.offsetSpace = MotionWarpOffsetSpace::TowardOwner;
//   target.locationOffset = Vec3d(100.0, 0.0, 0.0);
//   if (auto set = warping.SetTarget(target); !set) { ... }
struct MotionWarpTarget {
    Name name;
    // World 공간(cm)이다. component를 주면 거기서 읽은 자리로 바뀐다.
    Vec3d location;
    // Actor가 향할 방향이다. 메시가 Actor에 대해 돌아 있어도 그대로 준다. component를 주면 거기서
    // 읽은 방향으로 바뀐다.
    Rotator<double> rotation;
    MotionWarpTargetMode mode = MotionWarpTargetMode::Warp;

    // 아래는 컴포넌트를 목표로 할 때만 쓴다.
    WeakObjectRef<SceneComponent> component;
    // 본이나 소켓이다. 비어 있으면 컴포넌트의 자리다.
    Name bone;
    // 참이면 쓸 때마다 지금 자리를 읽는다. 거짓이면 목표를 줄 때의 자리다.
    bool follows = false;
    // TowardOwner의 방향은 목표를 줄 때마다 정한다. 지나는 중에 다시 주면 그때 주인이 있는 쪽이다.
    MotionWarpOffsetSpace offsetSpace = MotionWarpOffsetSpace::Target;
    Vec3d locationOffset;
    // 컴포넌트나 본의 축으로 더하는 회전이다.
    Rotator<double> rotationOffset;
};

} // namespace rocks
