#pragma once

#include <Base/Types.h>
#include <WorldConditions/WorldConditionResult.h>

namespace rocks {

class WorldConditionContext;

// 실행 조건의 기반이다(UE FWorldConditionBase의 실행 몫 — Docs/Design/SmartObject 2.5절).
// template이 가지고 만든 뒤 const로만 부른다. 식을 쓰는 곳마다 다른 값은 상태 memory에 둔다. 상태가
// 있는 조건은 WorldRuntimeConditionWithState<T>에서 파생한다.
//
// 콜백 안에서 자기 식의 WorldConditionState를 부르지 못한다(2.5절). 스레드: 식을 평가하는 스레드다.
class ROCKS_WORLDCONDITIONS_API WorldRuntimeCondition {
public:
    WorldRuntimeCondition(const WorldRuntimeCondition&) = delete;
    WorldRuntimeCondition& operator=(const WorldRuntimeCondition&) = delete;
    virtual ~WorldRuntimeCondition() noexcept;

    // 상태 memory의 크기와 정렬(2의 거듭제곱)이다. 0이면 상태가 없고 콜백의 state가 nullptr이다.
    virtual usize StateSize() const noexcept {
        return 0;
    }

    virtual usize StateAlignment() const noexcept {
        return 1;
    }

    // 상태를 제자리에 만들고 없앤다. StateSize가 0이면 부르지 않는다.
    virtual void ConstructState(void* state) const noexcept {
        (void)state;
    }

    virtual void DestroyState(void* state) const noexcept {
        (void)state;
    }

    // 평가를 시작하기 전에 한 번 부른다. event 구독처럼 비싼 준비를 한다. Persistent 문맥 data만
    // 있을 수 있다. 거짓이면 식 전체가 활성이 되지 않고, 이 조건의 Deactivate는 부르지 않는다.
    virtual bool Activate(WorldConditionContext& context, void* state) const noexcept {
        (void)context;
        (void)state;
        return true;
    }

    // 조건의 답이다. 부작용이 없어야 한다. 캐시 때문에 부르지 않을 수 있다.
    virtual WorldConditionResult Evaluate(WorldConditionContext& context,
                                          void* state) const noexcept = 0;

    // Activate가 참이었던 조건에 한 번 부른다. 구독을 푼다.
    virtual void Deactivate(WorldConditionContext& context, void* state) const noexcept {
        (void)context;
        (void)state;
    }

protected:
    WorldRuntimeCondition() noexcept = default;
};

} // namespace rocks
