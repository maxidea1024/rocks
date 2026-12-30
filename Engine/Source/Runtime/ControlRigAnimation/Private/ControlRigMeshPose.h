#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class PoseSkeleton;

namespace detail {

// 스켈레탈 메시의 자세를 읽고 만드는 계산이다(Docs/Design/ControlRig 12.4절). 자리는 모두 메시
// 기준(component 공간)이다.

// 모든 본의 자리를 out에 쓴다. component에 값이 없는 본은 값이 있는 가장 가까운 조상에 기준 자세를
// 이어 붙인다. evaluated는 값이 있는 본이고(오름차순) 비면 모두다. component와 out의 길이는 본의
// 수다.
ROCKS_CONTROLRIGANIMATION_API void ReadMeshPlaces(const PoseSkeleton& bones,
                                                  Span<const Transform3f> component,
                                                  Span<const uint16> evaluated,
                                                  Span<Transform3d> out) noexcept;

// 자리를 정할 본이다.
struct ControlRigPosedBone {
    uint32 bone = 0;
    Transform3d place;
    // 0보다 크고 1 이하다. 1보다 작으면 기준 자세의 local과 섞는다.
    float weight = 1.0f;
    // BuildMeshPose가 쓴다: 쓸 수 없는 자리라 기준 자세로 두었다.
    bool isRefused = false;
};

// 기준 자세에서 시작해 posed의 본을 놓은 local을 만든다. 나머지는 기준 자세 그대로 부모를 따른다.
// posed는 본의 번호 순이고 겹치지 않아야 한다. places는 작업 버퍼이자 결과의 자리다. places와
// local의 길이는 본의 수다. 할당하지 않는다.
ROCKS_CONTROLRIGANIMATION_API void BuildMeshPose(const PoseSkeleton& bones,
                                                 Span<ControlRigPosedBone> posed,
                                                 Span<Transform3d> places,
                                                 Span<Transform3f> local) noexcept;

} // namespace detail
} // namespace rocks
