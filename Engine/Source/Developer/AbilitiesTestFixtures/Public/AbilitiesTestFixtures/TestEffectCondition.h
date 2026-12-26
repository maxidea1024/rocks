#pragma once

#include <Abilities/EffectCondition.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

struct TestRuleProbe;

// 게임이 짠 적용 조건이다. 물을 때마다 probe에 적고 probe의 allows를 답한다. probe가 없으면 참이다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestEffectCondition final : public EffectCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEffectCondition(Allocator& allocator) noexcept : EffectCondition(allocator) {
    }

    ~TestEffectCondition() noexcept;

    Result<UniquePtr<EffectRuntimeCondition>>
    CreateRuntimeCondition(EffectDataReader& reader) const noexcept override;

    ROCKS_NATIVE() TestRuleProbe* probe = nullptr;
    // 참이면 실행 객체 대신 빈 포인터를 돌려준다.
    ROCKS_NATIVE() bool makesNothing = false;
};

} // namespace rocks::abilities_fixture
