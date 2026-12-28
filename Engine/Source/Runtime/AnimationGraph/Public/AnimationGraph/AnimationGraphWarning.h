#pragma once

#include <AnimationRuntime/SharedAnimationClipWarning.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 그래프를 메시와 연결하면서 건너뛰거나 바꾼 것의 종류다.
enum class AnimationGraphWarningKind : uint8 {
    // 그래프가 바로 재생하는 클립의 경고다(clip).
    Clip,
    // 그래프가 쓰는 블렌드 안의 클립의 경고다(index는 blends의 번호, clip).
    BlendClip,
    // 노드에 적은 본이 스켈레톤에 없다(index는 pose 노드의 번호, name).
    MissingBone,
    // 노드에 적은 블렌드 마스크가 스켈레톤에 없다(index는 pose 노드의 번호, name).
    MissingMask,
    // 노드에 적은 슬롯이 스켈레톤에 없다(index는 pose 노드의 번호, name).
    MissingSlot,
    // 노드에 적은 본별 블렌드 프로필이 메시에 없다(index는 pose 노드의 번호, name).
    MissingBlendProfile,
    // 다른 모듈의 노드가 알린 것이다(index는 pose 노드의 번호, problem, 있으면 name과 item).
    NodeProblem
};

// 연결의 경고 하나다(AnimationGraphBinding::Warnings).
struct AnimationGraphWarning {
    static constexpr uint32 NoItem = NumericLimits<uint32>::Max();

    AnimationGraphWarningKind kind = AnimationGraphWarningKind::Clip;
    uint32 index = 0;
    SharedAnimationClipWarning clip;
    Name name;
    // NodeProblem의 영어 문장이다. 정적 글자를 가리킨다.
    const char* problem = nullptr;
    // NodeProblem이 가리키는, 노드의 에셋 안의 번호다. 예: IK rig의 솔버.
    uint32 item = NoItem;
};

} // namespace rocks
