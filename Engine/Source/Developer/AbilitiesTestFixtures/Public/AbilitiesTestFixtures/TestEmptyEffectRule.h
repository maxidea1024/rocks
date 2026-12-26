#pragma once

#include <Abilities/EffectRule.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

// CreateRuntimeRule을 고쳐 쓰지 않은 규칙이다. 효과의 잘못으로 드러나야 한다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestEmptyEffectRule final : public EffectRule {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEmptyEffectRule(Allocator& allocator) noexcept : EffectRule(allocator) {
    }

    ~TestEmptyEffectRule() noexcept;
};

} // namespace rocks::abilities_fixture
