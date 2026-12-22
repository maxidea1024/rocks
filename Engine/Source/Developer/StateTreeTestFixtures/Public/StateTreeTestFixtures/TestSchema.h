#pragma once

#include <Core/Containers/Span.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeLinker.h>
#include <StateTree/StateTreeSchema.h>

namespace rocks::state_tree_fixture {

// 시험 스키마다(Docs/Design/StateTree 6.7절). 기본은 모든 노드·외부 data·상태 종류·선택 방식을
// 받고 문맥 data가 없다. 시험이 거부할 형식·종류, 완료 방식, 문맥 서술, Link 동작을 정한다(대개
// 저장하지 않는 C++ 칸).
ROCKS_CLASS()
class TestSchema : public StateTreeSchema {
    ROCKS_GENERATED_BODY()

public:
    explicit TestSchema(Allocator& allocator) noexcept : StateTreeSchema(allocator) {
    }

    bool IsNodeTypeAllowed(const TypeLease& nodeType) const noexcept override {
        return rejectedNodeType == TypeId{} || !nodeType.IsA(rejectedNodeType);
    }

    bool IsExternalItemAllowed(const TypeLease& type) const noexcept override {
        return rejectedExternalType == TypeId{} || type.Id() != rejectedExternalType;
    }

    bool IsStateTypeAllowed(StateTreeStateType type) const noexcept override {
        return !rejectStateType || type != rejectedStateType;
    }

    bool IsStateSelectionAllowed(StateTreeStateSelectionBehavior behavior) const noexcept override {
        return !rejectSelection || behavior != rejectedSelection;
    }

    bool AllowTasksCompletion() const noexcept override {
        return allowTasksCompletion;
    }

    bool IsScheduledTickAllowed() const noexcept override {
        return allowScheduledTick;
    }

    StateTreeStateSelectionRules StateSelectionRules() const noexcept override {
        return selectionRules;
    }

    Span<const StateTreeExternalDataDesc> ContextDataDescs() const noexcept override {
        return contextDescs;
    }

    // linkType이 있으면 연결하고 결과는 무시한다(스키마 안 연결 실패도 Error인지 본다). failLink면
    // 실패를 돌려준다.
    Result<void> Link(StateTreeLinker& linker) const noexcept override {
        if (linkType != TypeId{}) {
            static_cast<void>(linker.LinkExternalData(linkType, linkRequirement));
        }

        return failLink ? Result<void>::Failure(ErrorCode::InvalidArgument)
                        : Result<void>::Success();
    }

    // 이 형식(과 그 파생)의 노드를 받지 않는다(빈 값은 모두 받는다).
    ROCKS_NATIVE() TypeId rejectedNodeType;
    // 이 외부 data 형식을 받지 않는다(빈 값은 모두 받는다).
    ROCKS_NATIVE() TypeId rejectedExternalType;
    ROCKS_NATIVE() bool rejectStateType = false;
    ROCKS_NATIVE() StateTreeStateType rejectedStateType = StateTreeStateType::State;
    ROCKS_NATIVE() bool rejectSelection = false;
    ROCKS_NATIVE()
    StateTreeStateSelectionBehavior rejectedSelection = StateTreeStateSelectionBehavior::None;
    ROCKS_NATIVE() bool allowTasksCompletion = true;
    ROCKS_NATIVE()
    StateTreeStateSelectionRules selectionRules = StateTreeStateSelectionRules::Default;
    // 저장한다(패키지 왕복 뒤 다시 컴파일한 template을 견준다).
    ROCKS_PROPERTY() bool allowScheduledTick = false;
    // 문맥 서술이다(시험이 가진 배열 — 컴파일 동안 살아야 한다).
    ROCKS_NATIVE() Span<const StateTreeExternalDataDesc> contextDescs;
    ROCKS_NATIVE() TypeId linkType;
    ROCKS_NATIVE()
    StateTreeExternalDataRequirement linkRequirement = StateTreeExternalDataRequirement::Required;
    ROCKS_NATIVE() bool failLink = false;
};

} // namespace rocks::state_tree_fixture
