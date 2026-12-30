#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <GameplayStateTree/Script/StateTreeScriptCallState.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefs.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class Actor;
class AiController;

// Sparks로 만드는 StateTree 노드의 공통 기반이다(UE UStateTreeNodeBlueprintBase —
// Docs/Design/StateTree 13장). 직접 파생하지 않고 StateTreeScriptTask·StateTreeScriptCondition·
// StateTreeScriptEvaluator·StateTreeScriptConsideration에서 파생한다. 객체는 실행 노드가 World에
// 만들고 없앤다. 저장·복제하지 않는다.
//
// 값: 에셋 노드의 inputs에 든 값이 같은 이름의 필드에 들어오고, outputs에 든 이름의 필드가 다른
// 노드에 나간다(13.4절).
//
// 아래 함수는 노드가 도는 동안만 된다: task는 들어가서 나갈 때까지, evaluator는 tree가 도는 동안,
// condition과 consideration은 평가하는 동안이다. 그 밖에 부르면 Warning을 남기고 무시한다.
//
// 사용 예(Sparks — Retreat는 노드 stateLinks의 이름이다):
//   if (Health < 20.0) { RequestTransition("Retreat", StateTreeTransitionPriority.High); }
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_CLASS(ScriptType, ScriptWorldAccess, Abstract)
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptNodeBase : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptNodeBase(Allocator& allocator) noexcept;

    // --- 스크립트가 부르는 함수(13.8절) ---

    // tree에 event를 보낸다(UE SendEvent). origin은 보낸 쪽을 알리는 이름이다. 빈 태그와 가득 찬
    // 대기열은 Error 뒤 버린다.
    ROCKS_FUNCTION(ScriptCallable) void SendEvent(const tags::Tag& tag) noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    void SendEventWithOrigin(const tags::Tag& tag, StringView origin) noexcept;

    // 노드 stateLinks에서 이름이 link인 대상으로 옮겨 가자고 한다(UE RequestTransition). 다음 전환
    // 판정이 처리한다. 없는 이름은 Warning 뒤 무시한다. condition과 consideration에서 부르면 Error
    // 뒤 무시한다. evaluator의 첫 ReceiveTick은 tree가 상태에 들어가기 전이라 요청이 Warning 뒤
    // 버려진다.
    ROCKS_FUNCTION(ScriptCallable)
    void RequestTransition(StringView link, StateTreeTransitionPriority priority) noexcept;

    // 이 tree가 움직이는 Actor다(UE GetOwnerActor). AI Controller에 붙은 tree면 조종하는 Pawn이다.
    // 없거나 노드가 돌지 않으면 비었다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<Actor> OwnerActor() const noexcept;
    // 그 Actor를 움직이는 AI Controller다. 없거나 노드가 돌지 않으면 비었다.
    ROCKS_FUNCTION(ScriptCallable) WeakObjectRef<AiController> OwnerController() const noexcept;

    // 노드 references에서 이름이 name인 ref의 자리와 같은 이름의 필드 사이를 옮긴다(UE
    // GetPropertyReference — 13.11절). ReadReference는 자리의 값을 필드에 쓰고, WriteReference는
    // 필드의 값을 자리에 쓴다. 옮겼으면 참이다. 자리가 지금 없으면(묶지 않은 선택 ref, 활성이 아닌
    // 상태의 값 등) 알리지 않고 거짓이고, 없는 이름과 그 밖의 실패는 Warning 뒤 거짓이다. event를
    // 가리키는 ref에는 쓸 수 없다. struct 배열을 쓰다가 할당에 실패하면 앞 원소까지는 바뀌어 있다.
    //
    // 사용 예(Sparks):
    //   if (ReadReference("Health")) { Health = Health + 10.0; _ = WriteReference("Health"); }
    ROCKS_FUNCTION(ScriptCallable) bool ReadReference(StringView name) noexcept;
    ROCKS_FUNCTION(ScriptCallable) bool WriteReference(StringView name) noexcept;
    // 그 ref의 자리가 지금 있는지다(UE IsPropertyRefValid).
    ROCKS_FUNCTION(ScriptCallable) bool IsReferenceValid(StringView name) const noexcept;

    // --- 실행 노드 전용 ---

    // 실행 노드가 채우고 읽는다.
    StateTreeScriptCallState& CallState() noexcept {
        return call_;
    }

    const StateTreeScriptCallState& CallState() const noexcept {
        return call_;
    }

private:
    void Send(StringView function, tags::Tag tag, StringView origin) noexcept;
    // name의 ref로 action(context, 객체, ref)을 부른 결과다. 없는 이름은 Warning 뒤 거짓이다.
    template <class Action>
    bool UseReference(StringView function, StringView name, Action&& action) const noexcept;

    ROCKS_NATIVE() StateTreeScriptCallState call_;
};

} // namespace rocks
