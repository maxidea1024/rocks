#pragma once

#include <AnimationRuntime/AnimationBoneCurve.h>
#include <AnimationRuntime/AnimationBoneMask.h>
#include <AnimationRuntime/Composition/AnimationSlotGroupMember.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/SkeletonBoneTable.h>
#include <Object/AssetId.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>

namespace rocks {

// 그래프를 연결할 메시다(BindAnimationGraph의 인자 — Docs/Design/AnimationGraph 14.2절).
struct AnimationGraphMesh {
    SharedPtr<const PoseSkeleton> bones;
    // 메시의 스켈레톤으로 만든 본 표다.
    SharedPtr<const SkeletonBoneTable> skeletonBones;
    // 메시 스켈레톤의 대표 에셋 id다.
    AssetId skeleton;
    // 본에 연결한 커브와 스켈레톤의 블렌드 마스크다. 연결을 만드는 동안만 읽는다.
    Span<const AnimationBoneCurve> boneCurves;
    Span<const AnimationBoneMask> masks;
    // 스켈레톤의 슬롯과 그 그룹이다(ReadAnimationSlotGroups). 역시 연결을 만드는 동안만 읽는다.
    Span<const AnimationSlotGroupMember> slotGroups;
    // 스켈레톤의 커브 이름이다. 역시 연결을 만드는 동안만 읽는다.
    Span<const Name> curveNames;
};

} // namespace rocks
