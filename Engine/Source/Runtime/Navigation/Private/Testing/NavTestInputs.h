#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks::navigation {

// 시험용 Actor의 질의에 드는 값이다(Docs/Design/Navigation 10.4절). 하나라도 바뀌면 다시 찾는다.
// filter는 NavTestRun이 따로 견준다.
struct NavTestInputs {
    friend bool operator==(const NavTestInputs&, const NavTestInputs&) noexcept = default;

    Vec3d location;
    float agentRadius = 0.0f;
    float agentHeight = 0.0f;
    Name agentName;
    Vec3d queryExtent;
    bool searchStart = false;
    float costLimitFactor = 0.0f;
    float minimumCostLimit = 0.0f;
    bool requireNavigableEndLocation = true;
    float cornerOffset = 0.0f;
    bool showDistanceToWall = false;
    bool showRaycastToTarget = false;
    int32 stepToDraw = -1;
    // 짝과 대상이다. 없으면 null이다.
    ObjectHandle partner;
    Vec3d partnerLocation;
    ObjectHandle target;
    Vec3d targetLocation;
    // 질의한 navmesh다. 없으면 빌드 번호가 0이다.
    usize agentIndex = 0;
    uint64 buildSerial = 0;
    uint64 version = 0;
};

} // namespace rocks::navigation
