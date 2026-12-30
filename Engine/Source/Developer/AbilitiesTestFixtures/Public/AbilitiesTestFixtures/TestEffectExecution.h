#pragma once

#include <Abilities/AttributeRef.h>
#include <Abilities/EffectExecution.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::abilities_fixture {

struct TestExecutionProbe;

// 게임이 짠 실행 계산이다. 원본과 대상의 수치를 하나씩 잡고 probe가 정한 대로 한다. probe가 없으면
// 아무것도 내지 않는다.
ROCKS_CLASS()
class ROCKS_ABILITIESTESTFIXTURES_API TestEffectExecution final : public EffectExecution {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEffectExecution(Allocator& allocator) noexcept : EffectExecution(allocator) {
    }

    ~TestEffectExecution() noexcept;

    Result<UniquePtr<EffectRuntimeExecution>>
    CreateRuntimeExecution(EffectDataReader& reader) const noexcept override;

    // 비면 잡지 않는다. 원본의 것은 적용 값을 만들 때의 수로 굳고, 대상의 것은 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Execution") AttributeRef source;
    ROCKS_PROPERTY(Edit, Category = "Execution") AttributeRef target;

    ROCKS_NATIVE() TestExecutionProbe* probe = nullptr;
    // 참이면 실행 객체 대신 빈 포인터를 돌려준다.
    ROCKS_NATIVE() bool makesNothing = false;
};

} // namespace rocks::abilities_fixture
