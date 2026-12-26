#pragma once

#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

namespace detail {
class ActiveEffectList;
} // namespace detail

// 실행 계산의 결과다(UE FGameplayEffectCustomExecutionOutput — Docs/Design/Abilities 5.6절). 계산이
// 끝난 뒤에 대상에 한다. 계산이 실패하면 모두 버린다.
class ROCKS_ABILITIES_API EffectExecutionOutput {
public:
    EffectExecutionOutput(const EffectExecutionOutput&) = delete;
    EffectExecutionOutput& operator=(const EffectExecutionOutput&) = delete;

    // 대상의 수치 attribute의 바탕값에 할 변경을 낸다. 낸 차례대로 한다. 대상에 그 수치가 없으면
    // 넘긴다. 빈 수치나 유한하지 않은 크기를 냈거나 메모리가 모자라면 계산 전체가 실패한다. 그래서
    // 하나하나 확인하지 않아도 된다.
    //
    // 사용 예(피해의 절반을 되돌려 받는다):
    //   output.Add(health_, AttributeOp::Add, -damage);
    void Add(const AttributeKey& attribute, AttributeOp op, float magnitude) noexcept;

    // 낸 크기에 쌓인 수가 이미 들어 있다. 부르지 않으면 효과의 scaleByStacks에 따라 곱한다.
    void HandleStacks() noexcept {
        handlesStacks_ = true;
    }

    // 계산이 연출을 스스로 보낸다. 이번 실행의 Executed 신호를 보내지 않는다.
    void HandleCues() noexcept {
        handlesCues_ = true;
    }

    // 항목의 links를 건다.
    void ApplyLinks() noexcept {
        appliesLinks_ = true;
    }

private:
    friend class detail::ActiveEffectList;

    struct Change {
        AttributeKey attribute{};
        AttributeOp op = AttributeOp::Add;
        float magnitude = 0.0f;
    };

    explicit EffectExecutionOutput(Allocator& allocator) noexcept : changes_(allocator) {
    }

    // 쌓인 수를 곱한다. 오류: Add가 실패했으면 그것, 곱한 것이 유한하지 않으면 InvalidArgument.
    Result<void> Finish(uint32 stacks) noexcept;

    Array<Change> changes_;
    // Add의 첫 실패다.
    ErrorCode error_ = ErrorCode::None;
    bool handlesStacks_ = false;
    bool handlesCues_ = false;
    bool appliesLinks_ = false;
};

} // namespace rocks
