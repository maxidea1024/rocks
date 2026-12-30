#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <StateTree/StateTreeEvaluator.h>
#include <StateTree/StateTreePropertyBinding.h>
#include <StateTree/StateTreePropertyFunction.h>
#include <StateTree/StateTreeSchema.h>
#include <StateTree/StateTreeState.h>
#include <StateTree/StateTreeTask.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// StateTree 에셋이다(UE UStateTree의 편집 데이터 몫 UStateTreeEditorData — Docs/Design/StateTree
// 3.4절). 편집 데이터만 저장하고 실행 사본(StateTreeTemplate)은 로드 쪽이 BuildStateTreeTemplate로
// 만든다(SRD2). 상태·전환·노드는 이 에셋의 하위 객체다.
//
// 사용 예(코드로 만들기):
//   auto tree = registry.NewObject<StateTree>(access, TypeIdOf<StateTree>(), package, "");
//   auto root = registry.NewObject<StateTreeState>(access, TypeIdOf<StateTreeState>(),
//                                                  tree.Value().Handle(), "Root");
//   // 쓰기 Borrow 안에서 registry.AddReference(access, tree, data.subTrees, root).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTree final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTree(Allocator& allocator) noexcept
        : subTrees(allocator), evaluators(allocator), globalTasks(allocator), bindings(allocator),
          propertyFunctions(allocator) {
    }

    // 스키마다(UE EditorData->Schema — Docs/Design/StateTree 6.2절). 이 에셋의 하위 객체이고
    // 없으면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") ObjectRef<StateTreeSchema> schema;
    // 맨 위 상태들이다(UE SubTrees). Subtree 종류가 아닌 것이 뿌리 frame이 된다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") ObjectRefArray<StateTreeState> subTrees;
    // 전역 evaluator다(UE Evaluators).
    ROCKS_PROPERTY(Edit, Category = "StateTree") ObjectRefArray<StateTreeEvaluator> evaluators;
    // 전역 task다(UE GlobalTasks).
    ROCKS_PROPERTY(Edit, Category = "StateTree") ObjectRefArray<StateTreeTask> globalTasks;
    // 전역 task 완료 방식이다(UE GlobalTasksCompletion).
    ROCKS_PROPERTY(Edit, Category = "StateTree")
    StateTreeTaskCompletionType globalTasksCompletion = StateTreeTaskCompletionType::Any;
    // 전역 매개변수의 binding id다(UE RootParametersGuid). 매개변수가 있으면 비지 않고 겹치지
    // 않아야 한다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") Guid parametersId;
    // 전역 매개변수의 서술과 기본값이다(UE RootParameterPropertyBag). 모든 노드와 상태 매개변수가
    // binding 소스로 쓰고, StateTreeStartParameters::globalParameters가 실행마다 바꾼다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") PropertyBag parameters;
    // property binding 목록이다(UE EditorData->EditorBindings — Docs/Design/StateTree 7.4절).
    // 같은 대상 경로가 둘 이상이면 컴파일 Error다.
    ROCKS_PROPERTY(Edit, Category = "StateTree") Array<StateTreePropertyBinding> bindings;
    // binding의 소스를 계산하는 함수들이다(UE는 binding 안 PropertyFunctionNode — Docs/Design/
    // StateTree 10.7절). 어느 binding이 쓰는지는 binding의 소스 id가 정한다. 순서는 뜻이 없다.
    ROCKS_PROPERTY(Edit, Category = "StateTree")
    ObjectRefArray<StateTreePropertyFunction> propertyFunctions;
};

} // namespace rocks
