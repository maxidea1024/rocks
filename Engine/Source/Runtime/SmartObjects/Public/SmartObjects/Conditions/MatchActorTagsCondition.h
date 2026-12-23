#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldCondition.h>

namespace rocks {

// 객체를 가진 Actor의 태그가 query에 맞는지 본다(UE FWorldCondition_SmartObjectActorTagQuery —
// Docs/Design/SmartObject 4.10절). Actor는 tags::ITagOwner를 구현해야 한다. Actor의 태그가 바뀐
// 것을 알 길이 없어 볼 때마다 다시 묻는다. 컴포넌트 없는 객체는 거짓이다.
ROCKS_CLASS(DisplayName = "Match Actor Tags", Category = "Smart Object")
class ROCKS_SMARTOBJECTS_API MatchActorTagsCondition final : public WorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit MatchActorTagsCondition(Allocator& allocator) noexcept
        : WorldCondition(allocator), query(allocator) {
    }

    Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override;

    // 비면 아무 태그에도 맞지 않으므로 만들기가 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Condition",
                   Help = "Tags of the actor that has the smart object must match this query.")
    tags::TagQuery query;
};

} // namespace rocks
