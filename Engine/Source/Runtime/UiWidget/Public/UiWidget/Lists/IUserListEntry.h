#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 목록 엔트리 Widget의 선택·펼침·반납 계약이다(UE IUserListEntry — Docs/Design/UiToolkit/
// 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.1절). 엔트리 클래스(ListViewWidget::
// SetEntryWidgetClass·에셋 controller)가 구현하면 목록이 선택·펼침·반납을 바뀔 때만 알리고, 클릭
// 선택을 엔트리에 묻는다. 항목 객체까지 받으려면 파생 IUserObjectListEntry를 구현한다.
// 구현하지 않은 엔트리도 쓸 수 있다(통지만 없다 — 엔트리 ViewModel만으로 쓰는 엔트리).
//
// Sparks 클래스도 구현한다. 목록은 리플렉션 함수 호출로 부르므로 C++ 재정의와 Sparks 구현이
// 같은 경로다. 모든 함수에 C++ 기본 본문이 있지만 Sparks 클래스는 함수 넷을 모두 구현한다(S0324).
//
// 사용 예(선택 테두리를 바꾸는 엔트리):
//   class InventoryEntryWidget : public UserWidget, public IUserListEntry {
//       void OnItemSelectionChanged(bool selected) noexcept override { ... }
//       void OnEntryReleased() noexcept override { ... }
//   };
//
// 스레드: 목록이 붙은 Application의 UI 스레드에서 부른다.
ROCKS_INTERFACE(ScriptType)
class ROCKS_UIWIDGET_API IUserListEntry {
    ROCKS_GENERATED_BODY()

public:
    // 항목의 선택 상태가 바뀌었다(바뀔 때만 — UE NativeOnItemSelectionChanged).
    ROCKS_FUNCTION(ScriptCallable) virtual void OnItemSelectionChanged(bool selected) noexcept {
        (void)selected;
    }

    // 트리 항목의 펼침 상태가 바뀌었다(바뀔 때만 — UE NativeOnItemExpansionChanged).
    ROCKS_FUNCTION(ScriptCallable) virtual void OnItemExpansionChanged(bool expanded) noexcept {
        (void)expanded;
    }

    // 엔트리가 항목을 놓고 목록에서 떨어진다(다른 항목에 다시 쓰일 수 있다 — UE
    // NativeOnEntryReleased). 붙잡은 항목 참조와 선택·펼침 표시를 여기서 놓는다 — 목록은 떨어질 때
    // 선택 해제 통지를 따로 내지 않는다(UE와 같다).
    ROCKS_FUNCTION(ScriptCallable) virtual void OnEntryReleased() noexcept {
    }

    // 이 엔트리의 항목을 클릭으로 고를 수 있는지다(UE IsListItemSelectable — 거짓이면 붙을 때
    // 선택도 해제된다). 화면 밖 항목까지 막으려면 ListViewWidget::SetIsItemSelectable을 쓴다.
    ROCKS_FUNCTION(Pure, ScriptCallable) virtual bool IsListItemSelectable() const noexcept {
        return true;
    }

protected:
    ~IUserListEntry() = default;
};

} // namespace rocks::ui
