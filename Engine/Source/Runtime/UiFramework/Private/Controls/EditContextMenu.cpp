#include <UiFramework/Controls/EditContextMenu.h>

#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 메뉴 묶음 제목과 항목 글자다(UE EditableTextContextMenu "Modify Text"와 FGenericCommands 이름 —
// 여러 부품이 같은 원문을 쓰는 항목은 CommonText).
constexpr TextLiteral ContextMenuHeading =
    Loc("UiFramework.EditableText.ModifyText", "Modify Text",
        {.note = "Heading of the context menu of a text box."});
constexpr TextLiteral CutLabel =
    Loc("UiFramework.EditableText.Cut", "Cut", {.note = "Verb. Command name."});

// 명령 단축키 표시다(Cmd인지는 호스트가 Platform으로 알린다 — 키 처리의 command 규칙).
KeyChord CommandChord(input::Key key, bool super) noexcept {
    KeyChord chord;
    chord.key = key;
    chord.super = super;
    chord.control = !super;
    return chord;
}

// 메뉴를 만들 때 정한 사용 가능 여부다(MenuRow는 만들 때 한 번 본다).
Delegate<bool()> Enabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

} // namespace

EditContextMenu::EditContextMenu(Allocator& allocator) noexcept : allocator_(allocator) {
}

EditContextMenu::~EditContextMenu() noexcept {
    Disconnect();
}

void EditContextMenu::SetHandlers(Handlers&& handlers) noexcept {
    handlers_ = Move(handlers);
}

bool EditContextMenu::IsOpen() const noexcept {
    return open_;
}

void EditContextMenu::Disconnect() noexcept {
    if (anchor_) {
        anchor_->DisconnectMenu();
    }

    handlers_ = {};
}

Result<void> EditContextMenu::Open(Element& owner, const SharedPtr<TextShaper>& shaper,
                                   const Platform& platform, Vec2 local, uint32 user,
                                   FocusCause cause) noexcept {
    if (!shaper || !Application::Find(owner)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!anchor_) {
        // 보이지 않는 자리 anchor다(26.9절). 생성기·통지는 이것을 raw로 부른다(소멸자가
        // DisconnectMenu로 끊는다).
        auto made = MenuAnchor::MakeContextAnchor(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateRaw(this, &EditContextMenu::Make));
        made.Value()->SetOnOpenChanged(
            Delegate<void(bool)>::CreateRaw(this, &EditContextMenu::OnOpenChanged));
        anchor_ = Move(made.Value());
    }

    if (open_) {
        anchor_->Close();
    }

    owner_ = &owner;
    shaper_ = shaper;
    platform_ = platform;
    // 붙여 넣기 가능 여부는 열 때 한 번 읽는다(UE는 그릴 때마다 읽는다 — 22.7a절).
    canPaste_ = false;
    if (platform_.readClipboardText) {
        String clipboard(allocator_);
        canPaste_ = platform_.readClipboardText(clipboard) && !clipboard.IsEmpty();
    }

    if (anchor_->Parent() != &owner) {
        if (auto added = owner.TryAddChild(anchor_); !added) {
            return added;
        }
    }

    // 초점이 메뉴로 가는 동안 owner가 초점 잃음을 미루게 한다. 팝업 층이 anchor 배치를 읽으므로
    // 열기 전에 원점에 둔다(지점은 OpenAt이 준다).
    open_ = true;
    auto opened = Arrange(owner);
    if (opened) {
        opened = anchor_->OpenAt(local, user, cause);
    }

    if (opened && !anchor_->IsOpen()) {
        opened = Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!opened) {
        open_ = false;
        (void)owner.RemoveChild(*anchor_);
    }

    owner.InvalidatePaint();
    return opened;
}

Result<void> EditContextMenu::Arrange(Element& owner) noexcept {
    if (!anchor_ || anchor_->Parent() != &owner) {
        return Result<void>::Success();
    }

    // 메뉴 왼쪽 위가 연 자리다(UE PushMenu 커서 자리 — 22.7a절).
    return anchor_->ArrangeIfNeeded(owner.GetGeometry().MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
}

Result<SharedPtr<Element>> EditContextMenu::Make() noexcept {
    if (!owner_ || !shaper_ || !handlers_.state.IsBound()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    // 메뉴 글자는 편집기 셰이퍼로 shaping한다(메뉴 스타일 글꼴 크기 — 26.9절).
    auto context = MenuContext::ForElement(allocator_, *owner_, shaper_, *anchor_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    MenuBuilder menu(context.Value(), anchor_.Get());
    const State state = handlers_.state.Execute();
    const bool super = platform_.commandIsSuper;
    const auto action = [this](EditMenuCommand command) noexcept {
        return Delegate<void()>::CreateLambda(
            [this, command]() noexcept { handlers_.run.ExecuteIfBound(command); });
    };
    menu.BeginSection(ContextMenuHeading);
    menu.AddEntry(CommonText::Undo,
                  {.execute = action(EditMenuCommand::Undo), .canExecute = Enabled(state.canUndo)},
                  CommandChord(input::Key::Z, super));
    menu.BeginSection();
    menu.AddEntry(CutLabel,
                  {.execute = action(EditMenuCommand::Cut),
                   .canExecute = Enabled(state.canEdit && state.canCopy && state.hasSelection)},
                  CommandChord(input::Key::X, super));
    menu.AddEntry(CommonText::Copy,
                  {.execute = action(EditMenuCommand::Copy),
                   .canExecute = Enabled(state.canCopy && state.hasSelection)},
                  CommandChord(input::Key::C, super));
    menu.AddEntry(CommonText::Paste,
                  {.execute = action(EditMenuCommand::Paste),
                   .canExecute = Enabled(state.canEdit && canPaste_)},
                  CommandChord(input::Key::V, super));
    KeyChord deleteChord;
    deleteChord.key = input::Key::Delete;
    menu.AddEntry(CommonText::Delete,
                  {.execute = action(EditMenuCommand::Delete),
                   .canExecute = Enabled(state.canEdit && state.hasSelection)},
                  deleteChord);
    menu.BeginSection();
    menu.AddEntry(CommonText::SelectAll, {.execute = action(EditMenuCommand::SelectAll)},
                  CommandChord(input::Key::A, super));
    handlers_.extend.ExecuteIfBound(menu);
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

void EditContextMenu::OnOpenChanged(bool open) noexcept {
    if (open || !open_) {
        return;
    }

    open_ = false;
    // 자리 anchor는 열린 동안만 자식이다.
    if (owner_ && anchor_->Parent() == owner_) {
        (void)owner_->RemoveChild(*anchor_);
    }

    handlers_.closed.ExecuteIfBound();
}

} // namespace rocks::ui
