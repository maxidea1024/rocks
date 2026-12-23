#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/TypeLease.h>
#include <StateTree/StateTreeExternalDataDesc.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeLinker;

// StateTree 스키마다(UE UStateTreeSchema — Docs/Design/StateTree 6.2절, SRD42). 에셋 하위 객체로
// 에셋 칸 StateTree::schema에 놓는다. 쓰임새(컴포넌트·AI)마다 파생해 노드 형식·외부 data 허용,
// 상태 종류·선택 방식 제한, 문맥 data를 정한다. 파생의 설정(문맥 Actor 클래스 등)은 리플렉션
// 필드다. 컴파일이 읽고 template은 쥐지 않는다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class MySchema final : public StateTreeSchema {
//       ROCKS_GENERATED_BODY()
//   public:
//       bool IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept override {
//           return nodeType.IsA(TypeIdOf<MyTaskBase>());
//       }
//       Span<const StateTreeExternalDataDesc> ContextDataDescs() const noexcept override {
//           return Span<const StateTreeExternalDataDesc>(descs_);
//       }
//   };
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreeSchema : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeSchema(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 노드 형식(에셋 노드 클래스)을 받는지다(UE IsStructAllowed·IsClassAllowed). 거짓이면 그
    // 노드는 컴파일 Error다.
    virtual bool IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept {
        (void)nodeType;
        return false;
    }

    // 외부 data 형식을 받는지다(UE IsExternalItemAllowed — linker가 묻는다).
    virtual bool IsExternalItemAllowed(const TypeLease& type) const noexcept {
        (void)type;
        return false;
    }

    // 상태 종류를 받는지다(UE IsStateTypeAllowed). 거짓이면 그 상태는 컴파일 Error다.
    virtual bool IsStateTypeAllowed(StateTreeStateType type) const noexcept {
        (void)type;
        return true;
    }

    // 선택 방식을 받는지다(UE IsStateSelectionAllowed). 거짓이면 그 상태는 컴파일 Error다.
    virtual bool IsStateSelectionAllowed(StateTreeStateSelectionBehavior behavior) const noexcept {
        (void)behavior;
        return true;
    }

    // 완료 방식을 정할 수 있는지다(UE AllowTasksCompletion). 거짓이면 전역 task·상태의 완료 방식이
    // Any다.
    virtual bool AllowTasksCompletion() const noexcept {
        return true;
    }

    // 할 일이 없는 tree를 재울 수 있는지다(UE IsScheduledTickAllowed —
    // Docs/Design/StateTree 9.13절). 거짓이면 StateTreeExecutionContext::NextScheduledTick이 늘
    // EveryFrame이다. 참이면 가진 쪽이 NextScheduledTick과 StateTreeTickScheduler를 따라야 한다.
    virtual bool IsScheduledTickAllowed() const noexcept {
        return false;
    }

    // 이 스키마를 쓰는 tree가 상태를 고르는 규칙이다(UE GetStateSelectionRules —
    // Docs/Design/StateTree 10.12절). 컴파일 때 한 번 읽는다.
    virtual StateTreeStateSelectionRules StateSelectionRules() const noexcept {
        return StateTreeStateSelectionRules::Default;
    }

    // 실행 때 실행 문맥이 받아야 하는 문맥 data다(UE GetContextDataDescs). 배열은 이 스키마
    // 객체가 사는 동안 유효해야 한다(컴파일이 template으로 옮긴다).
    virtual Span<const StateTreeExternalDataDesc> ContextDataDescs() const noexcept {
        return {};
    }

    // 모든 노드 뒤에 부른다(UE Link). 스키마가 쓰는 외부 data를 연결한다. 실패는 컴파일 Error다.
    virtual Result<void> Link(StateTreeLinker& linker) const noexcept {
        (void)linker;
        return Result<void>::Success();
    }
};

} // namespace rocks
