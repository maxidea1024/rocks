#pragma once

#include <Ai/BehaviorTree/Decorators/BtDecoratorCheckGameplayTagsOnActor.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Platform/Atomics.h>
#include <Tags/TagMatchType.h>

namespace rocks {

// BtDecoratorCheckGameplayTagsOnActor 실행 노드다(UE UBTDecorator_CheckGameplayTagsOnActor —
// Docs/Design/AiRuntime 8.19절). 태그 안정 id를 갖고 실행마다 World 사전으로 푼다(같은 template을
// 사전이 다른 World가 나눠 쓴다).
class BtRuntimeCheckGameplayTagsOnActor final : public BtRuntimeDecorator {
public:
    // tags는 MaxCheckedTags개 이하다(만드는 쪽이 넘으면 만들기를 실패로 끝낸다).
    BtRuntimeCheckGameplayTagsOnActor(BlackboardKey key, tags::TagMatchType match,
                                      Span<const Guid> tags, String description) noexcept;

    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;

    Result<void> StaticDescription(String& out) const noexcept override;

    // `tags: {이름, ...}`다(World 사전 — 없는 태그는 안정 id).
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    BlackboardKey key_;
    tags::TagMatchType match_;
    Guid tags_[BtDecoratorCheckGameplayTagsOnActor::MaxCheckedTags];
    usize tagCount_ = 0;
    String description_;
    // 사전에 없는 태그 Warning을 냈는지다(노드마다 한 번 — 자주 평가되는 decorator의 로그 넘침을
    // 막는다. template은 component·World가 나눠 쓰므로 원자 값이다).
    mutable platform::Atomic<uint32> unknownTagWarned_{0u};
};

} // namespace rocks
