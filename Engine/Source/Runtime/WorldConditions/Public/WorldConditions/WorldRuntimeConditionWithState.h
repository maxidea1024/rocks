#pragma once

#include <Base/PlacementNew.h>
#include <Base/Types.h>
#include <WorldConditions/WorldRuntimeCondition.h>

namespace rocks {

// 상태 값 State를 쓰는 실행 조건의 기반이다(UE FStateType — Docs/Design/SmartObject 2.5절). State는
// 기본 생성되고 소멸자가 불리므로 구독 token처럼 정리가 필요한 값도 담는다.
//
// 사용 예:
//   struct LampState { WorldConditionInvalidator invalidator; };
//   class LampRuntime final : public WorldRuntimeConditionWithState<LampState> {
//       bool ActivateWith(WorldConditionContext& context, LampState& state) const noexcept override
//       {
//           state.invalidator = context.MakeInvalidator();
//           return true;
//       }
//       WorldConditionResult EvaluateWith(WorldConditionContext& context,
//                                         LampState& state) const noexcept override;
//   };
template <class State>
class WorldRuntimeConditionWithState : public WorldRuntimeCondition {
public:
    usize StateSize() const noexcept final {
        return sizeof(State);
    }

    usize StateAlignment() const noexcept final {
        return alignof(State);
    }

    void ConstructState(void* state) const noexcept final {
        ::new (state) State();
    }

    void DestroyState(void* state) const noexcept final {
        static_cast<State*>(state)->~State();
    }

    bool Activate(WorldConditionContext& context, void* state) const noexcept final {
        return ActivateWith(context, *static_cast<State*>(state));
    }

    WorldConditionResult Evaluate(WorldConditionContext& context,
                                  void* state) const noexcept final {
        return EvaluateWith(context, *static_cast<State*>(state));
    }

    void Deactivate(WorldConditionContext& context, void* state) const noexcept final {
        DeactivateWith(context, *static_cast<State*>(state));
    }

protected:
    WorldRuntimeConditionWithState() noexcept = default;

    virtual bool ActivateWith(WorldConditionContext& context, State& state) const noexcept {
        (void)context;
        (void)state;
        return true;
    }

    virtual WorldConditionResult EvaluateWith(WorldConditionContext& context,
                                              State& state) const noexcept = 0;

    virtual void DeactivateWith(WorldConditionContext& context, State& state) const noexcept {
        (void)context;
        (void)state;
    }
};

} // namespace rocks
