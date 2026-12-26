#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Tags/Tag.h>
#include <Tags/TagMatchType.h>

namespace rocks {

// blackboard key 객체가 태그를 가졌는지 보는 decorator다(UE UBTDecorator_CheckGameplayTagsOnActor —
// Docs/Design/AiRuntime 8.19절). 태그는 FindTagOwner로 찾는다(key 객체 자신, 거기 붙은
// 컴포넌트, Pawn의 PlayerState). 어디에도 없으면 거짓이다. 태그는 World 사전으로 풀고 부모 태그도
// 맞는다(owned `A.B`는 `A`와 맞는다). 중단 모드는 None뿐이다.
// actorToCheck의 기본 key는 SelfActor다(생성자는 Name pool이 없어 None으로 두고 만들 때
// SelfActor로 푼다 — 8.17절).
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorCheckGameplayTagsOnActor final : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorCheckGameplayTagsOnActor(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 판정 태그 수의 상한이다(넘으면 template 만들기가 Error 뒤 CapacityExceeded — 실행 판정은
    // 할당 없이 stack 배열로 푼다).
    static constexpr usize MaxCheckedTags = 32;

    // 태그를 볼 객체다(UE ActorToCheck, Object Actor, 기본 SelfActor).
    ROCKS_PROPERTY(Edit, Category = "GameplayTagCheck") BlackboardKeySelector actorToCheck;
    // 하나라도(Any) 또는 모두(All)다(UE TagsToMatch, 기본 Any).
    ROCKS_PROPERTY(Edit, Category = "GameplayTagCheck")
    tags::TagMatchType tagsToMatch = tags::TagMatchType::Any;
    // 판정 태그다(UE GameplayTags).
    ROCKS_PROPERTY(Edit, Category = "GameplayTagCheck") tags::TagSet gameplayTags;
};

} // namespace rocks
