#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementRef.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigPoseKind.h>
#include <ControlRig/RigSpace.h>
#include <ControlRig/RigValueView.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>

// 계층의 노드가 함께 쓰는 읽기와 섞기다(Docs/Design/ControlRig 9.2, 9.3절).
namespace rocks::rig_nodes {

// 자리가 있는 요소의 번호다. 없으면 MissingElement를, 커브면 WrongElementKind를 알리고 NoElement다.
uint32 FindPlacedElement(RigNodeContext& context, const RigValueView& element) noexcept;
uint32 FindPlacedElement(RigNodeContext& context, const RigElementRef& element) noexcept;

RigSpace ReadSpace(const RigValueView& value) noexcept;

// Initial 핀이다.
inline RigPoseKind ReadPose(const RigValueView& isInitial) noexcept {
    return isInitial.Get<bool>() ? RigPoseKind::Initial : RigPoseKind::Current;
}

// Move Children 핀이다.
inline RigChildMotion ReadChildMotion(const RigValueView& movesChildren) noexcept {
    return movesChildren.Get<bool>() ? RigChildMotion::Follow : RigChildMotion::Stay;
}

// Weight 핀을 0에서 1로 자른다. 거짓이면 할 일이 없다: 아주 작거나, 유한하지 않아 NotFinite를
// 알렸다. 1에 아주 가까우면 1이다.
bool ReadWeight(RigNodeContext& context, const RigValueView& value, double& out) noexcept;

// 가중이 0이어도 기억을 이어 가는 노드가 읽는다. 할 일이 없는 가중이면 out이 0이다. 거짓이면
// NotFinite를 알렸다.
bool ReadWeightOrZero(RigNodeContext& context, const RigValueView& value, double& out) noexcept;

// 노드가 보이는 변환이다. 컨트롤의 Initial에서 local은 값 × 오프셋이다. 그 밖에는 계층의 것이다.
Transform3d ReadElement(const RigHierarchy& hierarchy, uint32 element, RigSpace space,
                        RigPoseKind pose) noexcept;

// 컨트롤이 기억한 각도다. 각도가 없는 요소면 0이다.
Rotator<double> ReadControlAngles(const RigHierarchy& hierarchy, uint32 element,
                                  RigPoseKind pose) noexcept;

// 요소에 쓸 변환의 회전을 길이 1로 한다. 거짓이면 유한하지 않거나 회전의 길이가 0이고, 요소의 키와
// 함께 NotFinite를 알렸다.
bool NormalizeTarget(RigNodeContext& context, uint32 element, Transform3d& target) noexcept;
bool NormalizeTarget(RigNodeContext& context, const RigElementKey& key,
                     Transform3d& target) noexcept;

// from에서 to로 weight만큼 간 것이다. 자리와 크기는 직선이고 회전은 짧은 쪽이다. 같은 성분은
// 비트까지 그대로다.
Transform3d BlendTransforms(const Transform3d& from, const Transform3d& to, double weight) noexcept;

} // namespace rocks::rig_nodes
