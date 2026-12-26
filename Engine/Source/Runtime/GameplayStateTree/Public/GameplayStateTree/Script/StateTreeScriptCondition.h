#pragma once

#include <Core/Result.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeBase.h>

namespace rocks {

// Sparks로 만드는 condition의 기반이다(UE UStateTreeConditionBlueprintBase — Docs/Design/StateTree
// 13장). 에셋의 StateTreeScriptConditionNode가 파생 클래스를 고른다. 객체 하나를 tree가 도는 동안
// 평가마다 다시 쓴다. 그래서 inputs에 없는 필드는 앞 평가의 값이 남는다.
//
// 사용 예(Sparks):
//   class IsHurt : StateTreeScriptCondition {
//       var Health: float32 = 0.0;
//       var Limit: float32 = 30.0;
//
//       override fn ReceiveTestCondition(): Result<bool> { return Health < Limit; }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptCondition : public StateTreeScriptNodeBase {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptCondition(Allocator& allocator) noexcept;

    // 조건이 맞는지다. 오류를 돌려주면 Error를 남기고 거짓으로 본다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<bool> ReceiveTestCondition() noexcept;
};

} // namespace rocks
