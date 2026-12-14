#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <Animation/AnimationClip.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// controller Pawn의 첫 SkeletalMeshComponent로 애니메이션 하나를 재생하는 task다(UE
// UBTTask_PlayAnimation — Docs/Design/AiRuntime 8.21절). nonBlocking이면 곧바로 Succeeded, 아니면
// 클립 재생 길이가 지난 뒤 Succeeded다(looping이면 중단까지 InProgress). 클립은 비동기로 로드되므로
// 길이는 로드 뒤에 알고, 시작부터 지난 시간과 비교한다. 끝나거나 중단되면 이전 모드가 애니메이션
// 그래프였을 때 그 모드로 되돌린다.
ROCKS_CLASS()
class ROCKS_AI_API BtTaskPlayAnimation final : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskPlayAnimation(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 재생할 애니메이션이다(UE AnimationToPlay — Pawn 메시의 스켈레톤과 맞아야 한다).
    ROCKS_PROPERTY(Edit, Category = "Node") SoftObjectRef<AnimationAsset> animationToPlay;
    // 반복 재생이다(UE bLooping, 기본 거짓).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool looping;
    // 참이면 재생만 걸고 곧바로 끝난다(UE bNonBlocking, 기본 거짓).
    ROCKS_PROPERTY(Edit, Category = "Node") ValueOrBlackboardKeyBool nonBlocking;
};

} // namespace rocks
