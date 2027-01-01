#include <UiFramework/Controls/EditableText.h>

#include <UiFramework/Application/Application.h>

// 편집 문맥 메뉴·오른쪽 끌기 스크롤·편집 명령이다(Docs/Design/UiToolkit 22.7a절 — UE
// FSlateEditableTextLayout BuildDefaultContextMenu·HandleMouseButtonDown/Up,
// SMultiLineEditableText OnMouseMove).
namespace rocks::ui {

bool EditableText::IsContextMenuOpen() const noexcept {
    return contextMenu_.IsOpen();
}

bool EditableText::ToLocal(Vec2 window, Vec2& local) const noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    local = inverse.Apply(window);
    return local.IsFinite();
}

void EditableText::CopySelection(bool cut) noexcept {
    const usize begin = anchor_ < caret_ ? anchor_ : caret_;
    const usize end = anchor_ < caret_ ? caret_ : anchor_;
    // 비밀번호는 복사하지 않는다. 읽기 전용은 잘라내지 않는다(UE CanExecuteCut·Copy).
    if (password_ || begin == end || (cut && readOnly_)) {
        return;
    }

    const StringView selection = text_.View().SliceBytes(begin, end - begin);
    if (platform_.writeClipboardText && platform_.writeClipboardText(selection) && cut) {
        Replace(begin, end, {});
    }
}

void EditableText::PasteClipboard() noexcept {
    if (readOnly_) {
        return;
    }

    const usize begin = anchor_ < caret_ ? anchor_ : caret_;
    const usize end = anchor_ < caret_ ? caret_ : anchor_;
    String clipboard(allocator_);
    const bool read = platform_.readClipboardText && platform_.readClipboardText(clipboard);
    if (read && !clipboard.IsEmpty()) {
        Paste(begin, end, clipboard.View());
    } else {
        pasteOther_.ExecuteIfBound();
    }
}

void EditableText::SetPasteFallback(Delegate<bool()>&& canPaste,
                                    Delegate<void()>&& paste) noexcept {
    canPasteOther_ = Move(canPaste);
    pasteOther_ = Move(paste);
}

void EditableText::DeleteSelection() noexcept {
    const usize begin = anchor_ < caret_ ? anchor_ : caret_;
    const usize end = anchor_ < caret_ ? caret_ : anchor_;
    if (!readOnly_ && begin != end) {
        Replace(begin, end, {});
    }
}

void EditableText::UndoEdit() noexcept {
    // UE Undo: 조합 중이면 하지 않는다(3369–3371행).
    if (!composing_) {
        RestoreHistory(false);
    }
}

PointerReply EditableText::OnRightPointer(const PointerEvent& event) noexcept {
    Vec2 local;
    if (event.type == PointerEventType::Down) {
        // 조합 중의 누름은 먹는다(왼쪽 누름과 같은 규칙).
        if (composing_) {
            return {.handled = true};
        }

        if (grab_.IsPressed() || !label_ || !ToLocal(event.position, local)) {
            return {};
        }

        // 선택 밖을 누르면 선택을 풀고 caret을 옮긴다. 선택 안이면 그 선택을 메뉴가
        // 쓴다(UE HandleMouseButtonDown 1354–1363행).
        const usize begin = anchor_ < caret_ ? anchor_ : caret_;
        const usize end = anchor_ < caret_ ? caret_ : anchor_;
        const usize at = PointerOffset(event.position);
        if (begin != end && (at < begin || at > end)) {
            MoveCaret(at, false);
        }

        MarkInteraction();
        return grab_.Press(event, local);
    }

    if (!grab_.IsPressed()) {
        return {};
    }

    if (event.type == PointerEventType::Move) {
        // 여러 줄이고 넘칠 때만 끌기 스크롤이다.
        const bool overflows = multiline_ && contentSize_.y > viewSize_.y;
        if (const auto dragged = grab_.Drag(event, GetGeometry(), overflows)) {
            const float before = scroll_.y;
            SetScrollOffset(scroll_.y - *dragged);
            grab_.Follow(before - scroll_.y);
            InvalidatePaint();
        }

        return grab_.HeldReply();
    }

    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
        const bool scrolled = grab_.IsScrolling();
        const PointerReply reply = grab_.Release(GetGeometry());
        if (scrolled) {
            InvalidatePaint();
            return reply;
        }

        // 끌어 스크롤했으면 메뉴를 열지 않는다. 놓은 자리가 편집기 안이면 그 자리에
        // 연다(UE HandleMouseButtonUp 1436–1470행).
        const Vec2 size = GetGeometry().size;
        if (event.type == PointerEventType::Up && ToLocal(event.position, local) && local.x >= 0 &&
            local.y >= 0 && local.x <= size.x && local.y <= size.y) {
            (void)OpenContextMenu(local, FocusCause::Pointer);
        }

        return reply;
    }

    return {.handled = true};
}

Result<void> EditableText::OpenContextMenu(Vec2 local, FocusCause cause) noexcept {
    return label_ ? contextMenu_.Open(*this, shaper_, platform_, local, focusUser_, cause)
                  : Result<void>::Failure(ErrorCode::NotReady);
}

EditContextMenu::State EditableText::MenuState() noexcept {
    return {.canEdit = !readOnly_,
            .canUndo = !readOnly_ && !composing_,
            .canCopy = !password_,
            .hasSelection = anchor_ != caret_,
            .canPasteOther = canPasteOther_.IsBound() && canPasteOther_.Execute()};
}

void EditableText::RunMenuCommand(EditMenuCommand command) noexcept {
    switch (command) {
    case EditMenuCommand::Undo:
        UndoEdit();
        return;
    case EditMenuCommand::Cut:
        CopySelection(true);
        return;
    case EditMenuCommand::Copy:
        CopySelection(false);
        return;
    case EditMenuCommand::Paste:
        PasteClipboard();
        return;
    case EditMenuCommand::Delete:
        DeleteSelection();
        return;
    case EditMenuCommand::SelectAll:
        SelectAllText();
        return;
    }
}

void EditableText::OnContextMenuClosed() noexcept {
    MarkInteraction();
    // 초점이 편집기로 돌아오지 않았으면(메뉴 밖으로 옮김·트리에서 빠짐) 미룬 초점 잃음을
    // 처리한다(UE는 메뉴가 닫히면 편집기에 초점을 준다 — OnContextMenuClosed 2219–2224행).
    Application* app = Application::Find(*this);
    if (focused_ && (!app || app->GetFocus(focusUser_).Get() != this)) {
        HandleFocusLost(focusUser_);
    }
}

} // namespace rocks::ui
