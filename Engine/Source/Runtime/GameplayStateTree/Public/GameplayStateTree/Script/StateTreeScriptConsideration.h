#pragma once

#include <Core/Result.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeBase.h>

namespace rocks {

// Sparks로 만드는 consideration의 기반이다(UE UStateTreeConsiderationBlueprintBase —
// Docs/Design/StateTree 13장). 에셋의 StateTreeScriptConsiderationNode가 파생 클래스를 고른다.
// 객체의 수명은 StateTreeScriptCondition과 같다.
//
// 사용 예(Sparks):
//   class Hunger : StateTreeScriptConsideration {
//       var Food: float32 = 1.0;
//
//       override fn ReceiveGetScore(): Result<float32> { return 1.0 - Food; }
//   }
ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptConsideration : public StateTreeScriptNodeBase {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptConsideration(Allocator& allocator) noexcept;

    // 이 상태를 고르고 싶은 정도다. [0, 1]로 자른다. 오류를 돌려주면 Error를 남기고 0으로 본다.
    ROCKS_FUNCTION(ScriptOverridable) virtual Result<float> ReceiveGetScore() noexcept;
};

} // namespace rocks
