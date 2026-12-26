#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/BehaviorTree/Script/BtScriptDecorator.h>
#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>

namespace rocks {

// Sparks 클래스로 동작하는 decorator 노드다(UE 에셋의 BP decorator 노드 — Docs/Design/AiRuntime
// 14.4절·14.7절). 반전과 중단 모드는 기반 필드다. 실행 때 BT instance마다 scriptClass 객체를
// World에 만든다(AID82).
//
// 사용 예:
//   node->scriptClass = ClassRef<BtScriptDecorator>(isAwakeClassId);   // Sparks 클래스 TypeId
//   node->flowAbortMode = BtFlowAbortMode::Self;
ROCKS_CLASS()
class ROCKS_AI_API BtDecoratorScriptNode : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorScriptNode(Allocator& allocator) noexcept;

    // 실행 노드를 만든다. 오류(Error 로그 뒤): 클래스 null·기반 자신 InvalidArgument, 재정의 함수를
    // 찾지 못함 InvalidArgument, 할당 실패(노드별 값의 사본 포함).
    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 동작을 정하는 Sparks 클래스다(BtScriptDecorator 파생 — UE 노드 클래스 자체).
    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<BtScriptDecorator> scriptClass;

    // 이 노드의 객체에만 주는 필드 값이다(UE 노드에서 고친 BP 변수). 멤버 이름이 Sparks 필드
    // 이름이고 대소문자를 가린다. 종류와 형식이 필드와 같아야 한다. 객체를 만들 때 첫 hook 전에
    // 쓰고, 맞지 않는 멤버는 Error 뒤 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Script") PropertyBag scriptValues;

    // 조건을 tick마다 보지 않고 관찰하는 blackboard key가 바뀔 때만 다시 보는지다(UE
    // bCheckConditionOnlyBlackBoardChanges). `@edit`인 BlackboardScriptKey 필드가 없으면 뜻이 없다.
    ROCKS_PROPERTY(Edit, Category = "Script") bool checkConditionOnlyBlackboardChanges = false;

#if ROCKS_WITH_EDITOR_DATA
    // 설명에 보일 글이다(UE CustomDescription — WITH_EDITORONLY_DATA라 쿠킹에 없다).
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Script") String customDescription;
#endif
};

} // namespace rocks
