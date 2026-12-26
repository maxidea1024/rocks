#pragma once

#include <Core/Containers/Array.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskInstanceData.h>
#include <GameplayStateTree/Script/StateTreeScriptTask.h>
#include <GameplayStateTree/Script/StateTreeScriptStateLink.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeTask.h>

namespace rocks {

// Sparks 클래스로 동작하는 task 노드다(UE FStateTreeBlueprintTaskWrapper — Docs/Design/StateTree
// 13장).
//
// 사용 예:
//   node->scriptClass = ClassRef<StateTreeScriptTask>(waitClassId);   // Sparks 클래스의 TypeId
//   node->instance.inputs.AddProperties(types, allocator, descs);  // 이름은 스크립트 필드와 같게
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptTaskNode final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptTaskNode(Allocator& allocator) noexcept
        : StateTreeTask(allocator), stateLinks(allocator), instance(allocator) {
    }

    // 오류(Error 로그 뒤): 클래스가 비었거나 기반 자신이면 InvalidArgument, inputs·outputs·
    // references의 이름이나 형식이 등록된 클래스와 맞지 않으면 그 사유, stateLinks·references·
    // dispatchers·listeners의 이름이 비거나 겹치거나 link의 대상을 풀 수 없으면 InvalidArgument,
    // 할당 실패.
    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 동작을 정하는 Sparks 클래스다.
    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<StateTreeScriptTask> scriptClass;
    // 스크립트가 RequestTransition(이름)으로 옮겨 갈 상태들이다.
    ROCKS_PROPERTY(Edit, Category = "Script") Array<StateTreeScriptStateLink> stateLinks;
    // 같은 상태로 다시 선택될 때 새로 들어간 것으로 보는지다.
    ROCKS_PROPERTY(Edit, Category = "Script") bool shouldStateChangeOnReselect = true;
    // ReceiveTick을 부르는지다. 켜 두면 tree가 매 frame 돈다. tick을 쓰지 않는 task는 끈다.
    ROCKS_PROPERTY(Edit, Category = "Script") bool shouldCallTick = true;
    // event가 온 때만 ReceiveTick을 부르는지다.
    ROCKS_PROPERTY(Edit, Category = "Script") bool shouldCallTickOnlyOnEvents = false;
    // ReceiveTick 전에 binding이 걸린 inputs를 다시 쓰는지다.
    ROCKS_PROPERTY(Edit, Category = "Script") bool shouldCopyBoundPropertiesOnTick = true;
    // ReceiveExitState 전에 다시 쓰는지다.
    ROCKS_PROPERTY(Edit, Category = "Script") bool shouldCopyBoundPropertiesOnExitState = true;
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeScriptTaskInstanceData instance;
};

} // namespace rocks
