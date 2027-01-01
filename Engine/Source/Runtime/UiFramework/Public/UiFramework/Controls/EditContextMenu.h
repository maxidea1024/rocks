#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/EditMenuCommand.h>

namespace rocks::ui {

class MenuAnchor;
class MenuBuilder;
class TextShaper;

// 글자를 고치는 요소의 오른쪽 클릭 메뉴다(Docs/Design/UiToolkit 22.7a절 — UE
// FSlateEditableTextLayout::BuildDefaultContextMenu). 되돌리기·잘라내기·복사·붙여 넣기·삭제·전체
// 선택을 보이고, 고른 명령을 handlers.run으로 알린다.
//
// owner의 멤버로 둔다. 메뉴가 열린 동안 초점은 메뉴에 있으므로 owner는 IsOpen()이면 초점 잃음을
// 미루고, handlers.closed에서 초점이 돌아왔는지 본다.
//
// 사용 예:
//   menu_.SetHandlers({.state = ..., .run = ..., .closed = ...});            // 한 번
//   (void)menu_.Open(*this, shaper_, platform_, local, user, FocusCause::Pointer);
//   (void)menu_.Arrange(*this);                                              // Arrange 끝
//   menu_.Disconnect();                                                      // 소멸자 처음
class ROCKS_UIFRAMEWORK_API EditContextMenu final {
public:
    // 메뉴를 만들 때 한 번 읽는 owner의 상태다.
    struct State {
        bool canEdit = false;
        bool canUndo = false;
        bool canCopy = false;
        bool hasSelection = false;
        // 클립보드에 글이 없어도 붙여 넣을 것이 있다(EditableText::SetPasteFallback).
        bool canPasteOther = false;
    };

    struct Handlers {
        Delegate<State()> state{};
        Delegate<void(EditMenuCommand)> run{};
        Delegate<void()> closed{};
        // 메뉴 끝에 owner의 항목을 더한다(UE ContextMenuExtender). 비우면 더하지 않는다.
        Delegate<void(MenuBuilder&)> extend{};
    };

    explicit EditContextMenu(Allocator& allocator) noexcept;
    ~EditContextMenu() noexcept;
    EditContextMenu(const EditContextMenu&) = delete;
    EditContextMenu& operator=(const EditContextMenu&) = delete;

    void SetHandlers(Handlers&& handlers) noexcept;
    bool IsOpen() const noexcept;

    // owner 안 local 자리에 연다. 열려 있으면 닫고 다시 연다. 오류: Application에 붙지 않았거나
    // shaper가 없으면 NotReady, 열지 못하면 그 오류다.
    Result<void> Open(Element& owner, const SharedPtr<TextShaper>& shaper, const Platform& platform,
                      Vec2 local, uint32 user, FocusCause cause) noexcept;
    // 열린 메뉴의 자리를 배치한다. 열려 있지 않으면 아무것도 하지 않는다.
    Result<void> Arrange(Element& owner) noexcept;
    // 열린 메뉴를 닫고 더는 owner를 부르지 않는다.
    void Disconnect() noexcept;

private:
    Result<SharedPtr<Element>> Make() noexcept;
    void OnOpenChanged(bool open) noexcept;

    Allocator& allocator_;
    Handlers handlers_;
    // 메뉴 자리다(열린 동안만 owner의 자식).
    SharedPtr<MenuAnchor> anchor_;
    Element* owner_ = nullptr;
    SharedPtr<TextShaper> shaper_;
    Platform platform_{};
    bool open_ = false;
    bool canPaste_ = false;
};

} // namespace rocks::ui
