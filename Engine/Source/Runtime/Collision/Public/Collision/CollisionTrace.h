#pragma once

#include <Base/Types.h>
#include <Collision/CollisionTraceFilter.h>
#include <Collision/CollisionTypes.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 선이나 구를 start에서 end로 움직여 처음 막는 것을 찾는 물음이다(Docs/Design/ControlRig 17.1절).
// World 좌표, cm다.
struct CollisionTrace {
    Vec3d start;
    Vec3d end;
    // 0 이하면 선이다.
    double radius = 0.0;
    // channel, objectTypes, profile 가운데 이것이 고른 하나만 읽는다.
    CollisionTraceFilter filter = CollisionTraceFilter::Channel;
    CollisionChannel channel = CollisionChannel::Visibility;
    // 채널 번호의 bit다.
    uint64 objectTypes = 0;
    // 묻는 동안만 읽는다.
    StringView profile;
    // 참이면 단순한 모양 대신 삼각형과 견준다. 둘을 함께 보지 않으므로, 삼각형이 없는 메시는
    // 놓친다.
    bool traceComplex = true;
};

// CollisionTraceResult::Hit일 때의 답이다.
struct CollisionTraceHit {
    // 닿은 점이다. 처음부터 겹친 구면 가장 깊이 겹친 접촉점이다.
    Vec3d position;
    // 그 자리의 면의 바깥 방향이다. 구가 상자의 모서리에 닿아도 면의 것이다. 다른 모양의 모서리면
    // 닿은 점에서 구의 중심 쪽이다. 처음부터 겹친 구면 구를 밀어낼 방향이다.
    Vec3d normal;
    // 멈춘 자리의 구의 중심이다. 선이면 position이다(오차는 있다).
    Vec3d center;
};

} // namespace rocks
