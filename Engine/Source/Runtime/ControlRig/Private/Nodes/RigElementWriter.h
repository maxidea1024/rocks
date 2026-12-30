#pragma once

#include <Base/Types.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>

namespace rocks::rig_nodes {

// 노드 하나가 요소의 변환을 쓰는 방법이다(Docs/Design/ControlRig 9.3절). 컨트롤의 Initial에는 값이
// 아니라 오프셋을 쓴다. 만들기에서 Initial에 쓰면 Current에도 쓴다.
//
// 사용 예:
//   const RigElementWriter writer(context, space, RigPoseKind::Current, RigChildMotion::Follow);
//   Transform3d target = writer.Read(bone);
//   target.translation = place;
//   writer.WriteBlended(bone, target, weight);
class RigElementWriter {
public:
    RigElementWriter(RigExecutionContext& context, RigSpace space, RigPoseKind pose,
                     RigChildMotion children) noexcept;

    // 쓰는 자세의 지금 변환이다.
    Transform3d Read(uint32 element) const noexcept;

    // 쓰는 자세들이다. 여러 요소를 쓸 때는 자세마다 부모부터 쓴다.
    Span<const RigPoseKind> Poses() const noexcept;

    // 자세 하나에 쓴다. target은 유한하고 회전의 길이가 1이어야 한다. 쓰지 못하면 NotFinite를
    // 알린다.
    void Write(uint32 element, const Transform3d& target, RigPoseKind pose) const noexcept;

    // Current에 쓰고, 컨트롤이면 angles에 가장 가까운 각도를 기억한다. 담아 둔 자세를 되돌릴 때
    // 쓴다. target의 조건과 오류는 Write와 같다.
    void WriteCurrent(uint32 element, const Transform3d& target,
                      const Rotator<double>& angles) const noexcept;

    // 지금 변환에서 target으로 weight만큼 간 것을 쓴다. 쓸 수 없는 target이면 NotFinite를 알리고
    // 아무것도 쓰지 않는다.
    void WriteBlended(uint32 element, Transform3d target, double weight) const noexcept;

private:
    RigExecutionContext& context_;
    RigSpace space_;
    RigPoseKind pose_;
    RigChildMotion children_;
};

} // namespace rocks::rig_nodes
