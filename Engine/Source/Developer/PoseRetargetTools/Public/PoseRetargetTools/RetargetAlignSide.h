#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class RetargetMeshPoints;
class RetargetSkeleton;
struct RetargetPose;

// 리타깃 pose를 재거나 맞출 한쪽이다(Docs/Design/PoseRetarget 7.3절, 7.4절). 모두 빌린다.
struct RetargetAlignSide {
    // 연결(RetargetBinding)의 그쪽이다. 본과 사슬만 읽는다. 연결할 때의 pose는 쓰지 않는다.
    const RetargetSkeleton* skeleton = nullptr;
    // 메시의 기준 pose의 local 변환이다. 원본의 크기 설정을 곱하지 않은 것이고, 수는 skeleton의 본
    // 수다. 연결할 때 준 IkHierarchyInput::referenceLocal이다.
    Span<const Transform3f> referenceLocal{};
    // 지금의 리타깃 pose다. null이면 기준 pose다.
    const RetargetPose* pose = nullptr;
    // Mesh 방식에서만 쓴다.
    const RetargetMeshPoints* points = nullptr;
};

} // namespace rocks
