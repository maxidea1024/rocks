#pragma once

#include <Abilities/AttributeRef.h>
#include <Abilities/EffectRule.h>
#include <Abilities/LeveledValue.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>
#include <Tags/TagRequirements.h>

namespace rocks::abilities_fixture {

struct TestRuleProbe;

// 게임이 만든 규칙이다. 받은 호출을 probe에 적고 probe가 정한 대로 답한다. probe가 없으면 아무 일도
// 하지 않는 규칙이다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestEffectRule : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEffectRule(Allocator& allocator) noexcept
        : EffectRule(allocator), tags(allocator), requirements(allocator) {
    }

    ~TestEffectRule() noexcept;

    Result<UniquePtr<EffectRuntimeRule>>
    CreateRuntimeRule(EffectDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagSet tags;
    ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagRequirements requirements;
    // 음수면 규칙이 스스로 잘못이라고 알린다.
    ROCKS_PROPERTY(Edit, Category = "Rule") LeveledValue amount { 1.0f };
    // 비면 읽지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Rule") AttributeRef attribute;

    ROCKS_NATIVE() TestRuleProbe* probe = nullptr;
    // 참이면 실행 객체 대신 빈 포인터를 돌려준다.
    ROCKS_NATIVE() bool makesNothing = false;
};

} // namespace rocks::abilities_fixture
