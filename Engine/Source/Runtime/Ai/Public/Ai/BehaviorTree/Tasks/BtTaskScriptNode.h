#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>

namespace rocks {

// Sparks 클래스로 동작하는 task 노드다(UE 에셋의 BP task 노드 — Docs/Design/AiRuntime 14.4절).
// 에셋은 클래스 참조와 노드 설정만 갖고, 실행 때 BT instance마다 scriptClass 객체를 World에
// 만든다(AID82). 클래스는 template 때 해석하지 않는다(AID90 — instance 만들기 때 World 타입으로).
//
// 사용 예:
//   node->scriptClass = ClassRef<BtScriptTask>(patrolClassId);   // Sparks 클래스 TypeId
//   node->tickInterval = 0.5f;
ROCKS_CLASS()
class ROCKS_AI_API BtTaskScriptNode : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskScriptNode(Allocator& allocator) noexcept;

    // 실행 노드를 만든다. 오류(Error 로그 뒤): 클래스 null·기반 자신 InvalidArgument, 재정의 함수를
    // 찾지 못함 InvalidArgument, 할당 실패(노드별 값의 사본 포함).
    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // task 동작을 정하는 Sparks 클래스다(BtScriptTask 파생 — UE 노드 클래스 자체).
    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<BtScriptTask> scriptClass;

    // 이 노드의 객체에만 주는 필드 값이다(UE 노드에서 고친 BP 변수). 멤버 이름이 Sparks 필드
    // 이름이고 대소문자를 가린다. 종류와 형식이 필드와 같아야 한다. 객체를 만들 때 첫 hook 전에
    // 쓰고, 맞지 않는 멤버는 Error 뒤 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Script") PropertyBag scriptValues;

#if ROCKS_WITH_EDITOR_DATA
    // 설명 대신 보일 글이다(UE CustomDescription — WITH_EDITORONLY_DATA라 쿠킹에 없다, 편집기
    // 표시는 Strata 때).
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Script") String customDescription;
#endif

    // ReceiveTick 간격(초)이다(UE TickInterval — 0 이하면 매 tick, 기본 −1).
    ROCKS_PROPERTY(Edit, Category = "Script") float tickInterval = -1.0f;
};

} // namespace rocks
