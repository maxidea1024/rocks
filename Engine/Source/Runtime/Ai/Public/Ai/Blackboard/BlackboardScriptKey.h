#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks 노드가 고르는 blackboard key다(UE BP 노드의 FBlackboardKeySelector 변수 —
// Docs/Design/AiRuntime 14.9절). Sparks에는 Name이 없어 이름을 문자열로 갖는다. 번호는 갖지 않고,
// 함수가 부를 때마다 그 component의 blackboard에서 이름으로 찾는다(AID109).
//
// 사용 예(Sparks):
//   class Chase : BtScriptTask {
//       @edit var Target: BlackboardScriptKey;
//       override fn ReceiveExecute(_: Actor?) {
//           if (BlackboardValueAsActor(Target) == null) { FinishExecute(false); }
//       }
//   }
//
// 노드 객체를 만들 때 이름을 트리의 blackboard로 확인한다. 이름이 비었고 noneIsAllowed가 거짓이면
// 첫 key 이름을 채운다. 스레드: 노드 객체를 가진 World의 게임 스레드 전용이다.
ROCKS_STRUCT(ScriptType)
struct BlackboardScriptKey {
    ROCKS_GENERATED_BODY()

    explicit BlackboardScriptKey(Allocator& allocator) noexcept : keyName(allocator) {
    }

    // key 이름이다(대소문자를 가리지 않는다. 비면 없음 — UE SelectedKeyName).
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Blackboard") String keyName;
    // 빈 이름을 그대로 두는지다(UE bNoneIsAllowedValue).
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Blackboard") bool noneIsAllowed = false;
};

} // namespace rocks
