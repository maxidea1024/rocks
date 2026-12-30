#pragma once

#include <GameplayStateTree/Script/StateTreeScriptNodeBase.h>

namespace rocks {

// Sparks로 만드는 evaluator의 기반이다(UE UStateTreeEvaluatorBlueprintBase — Docs/Design/StateTree
// 13장). 에셋의 StateTreeScriptEvaluatorNode가 파생 클래스를 고른다. tree가 도는 동안 객체 하나다.
//
// 사용 예(Sparks — Distance는 노드의 outputs에 두어 다른 노드가 읽는다):
//   class TargetSense : StateTreeScriptEvaluator {
//       var Target: Actor?;
//       var Distance: float = 0.0;
//
//       override fn ReceiveTick(_: float32) { Distance = MeasureTo(Target); }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptEvaluator : public StateTreeScriptNodeBase {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptEvaluator(Allocator& allocator) noexcept;

    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveTreeStart() noexcept;
    // 돌아온 뒤 이 객체가 기다리던 비동기는 취소된다.
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveTreeStop() noexcept;
    ROCKS_FUNCTION(ScriptOverridable) virtual void ReceiveTick(float deltaSeconds) noexcept;
};

} // namespace rocks
