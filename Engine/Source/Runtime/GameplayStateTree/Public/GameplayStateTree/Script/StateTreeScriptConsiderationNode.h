#pragma once

#include <Core/Containers/Array.h>
#include <GameplayStateTree/Script/StateTreeScriptConsideration.h>
#include <GameplayStateTree/Script/StateTreeScriptTestInstanceData.h>
#include <GameplayStateTree/Script/StateTreeScriptTestRuntimeData.h>
#include <GameplayStateTree/Script/StateTreeScriptStateLink.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreeConsideration.h>

namespace rocks {

// Sparks 클래스로 동작하는 consideration 노드다(UE FStateTreeBlueprintConsiderationWrapper —
// Docs/Design/StateTree 13장).
//
// 사용 예:
//   node->scriptClass = ClassRef<StateTreeScriptConsideration>(hungerClassId);   // Sparks 클래스의
//   TypeId node->instance.inputs.AddProperties(types, allocator, descs);  // 이름은 스크립트 필드와
//   같게
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeScriptConsiderationNode final
    : public StateTreeConsideration {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeScriptConsiderationNode(Allocator& allocator) noexcept
        : StateTreeConsideration(allocator), stateLinks(allocator), instance(allocator) {
    }

    // 오류(Error 로그 뒤): 클래스가 비었거나 기반 자신이면 InvalidArgument, inputs·references의
    // 이름이나 형식이 등록된 클래스와 맞지 않으면 그 사유, stateLinks·references의 이름이 비거나
    // 겹치거나 대상을 풀 수 없으면 InvalidArgument, 할당 실패.
    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override;

    // 동작을 정하는 Sparks 클래스다.
    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<StateTreeScriptConsideration> scriptClass;
    // 스크립트가 RequestTransition(이름)으로 옮겨 갈 상태들이다.
    ROCKS_PROPERTY(Edit, Category = "Script") Array<StateTreeScriptStateLink> stateLinks;
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeScriptTestInstanceData instance;

private:
    // 실행마다 새로 시작하는 기본값이다.
    ROCKS_NATIVE() StateTreeScriptTestRuntimeData runtime_;
};

} // namespace rocks
