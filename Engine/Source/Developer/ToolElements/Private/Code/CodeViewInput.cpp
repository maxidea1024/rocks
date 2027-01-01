#include "CodeLineLabels.h"
#include "CodeLineWidths.h"

#include <ToolElements/Editing/ElementInput.h>
#include <ToolElements/Code/CodeView.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>
#include <UiFramework/Text/TypedText.h>

// 키·포인터·초점·문맥 메뉴다(Docs/Design/UiToolkit 53.13.4절).
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeInput{"ToolElements.Code"};
constexpr uint8 WordClicks = 2;
constexpr uint8 LineClicks = 3;
// 화면 밖으로 끌 때 1초에 옮기는 거리는 벗어난 거리의 이 배다.
constexpr float DragScrollRate = 12.0f;
constexpr float FontSizeStep = 1.0f;
constexpr TextLiteral ApplyChangesLabel =
    Loc("ToolElements.CodeView.ApplyChanges", "Apply Changes", {.note = "Verb. Command name."});
constexpr TextLiteral ToggleCommentLabel =
    Loc("ToolElements.CodeView.ToggleComment", "Toggle Comment", {.note = "Verb. Command name."});

} // namespace

bool CodeView::IsInteractable() const noexcept {
    return IsEnabled();
}

bool CodeView::SupportsKeyboardFocus() const noexcept {
    return true;
}

const StyleBrush* CodeView::FocusOutlineBrush() const noexcept {
    return nullptr;
}

void CodeView::OnFocusReceived(uint32 user) noexcept {
    // 문맥 메뉴에서 돌아오는 초점이다. 초점을 잃은 적이 없는 것처럼 둔다(22.7a절).
    if (contextMenu_.IsOpen() && focused_) {
        // 메뉴가 초점을 쥔 동안에는 텍스트 입력의 주인이 바뀌어도 알림을 받지 못했다.
        const bool allowed = static_cast<bool>(FindTextInputService(user));
        if (allowed || textInput_) {
            OnTextInputOwnerChanged(user, allowed);
        }

        return;
    }

    focused_ = true;
    focusUser_ = user;
    followCaret_ = true;
    blink_.Restart(*this, true);
    ActivateTextInput();
    Refresh();
}

void CodeView::OnFocusLost(uint32 user) noexcept {
    // 초점이 문맥 메뉴로 갔다. 메뉴가 닫힐 때 돌아오지 않았으면 그때 처리한다.
    if (!contextMenu_.IsOpen()) {
        HandleFocusLost(user);
    }
}

void CodeView::HandleFocusLost(uint32 user) noexcept {
    if (!focused_ || user != focusUser_) {
        return;
    }

    focused_ = false;
    blink_.Stop(*this);
    EndDrag();
    InvalidatePaint();
    // 만들던 글자를 확정해 넣은 뒤 끈다(19.2절). 확정 알림이 그 글자를 본다.
    if (auto service = Move(textInput_)) {
        service->Deactivate(*this);
    }

    EndComposition();
    document_.BreakMerge();
    committed_.ExecuteIfBound(TextCommitReason::FocusLost);
}

void CodeView::OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept {
    if (!focused_ || user != focusUser_) {
        return;
    }

    // 비활성 편집기는 글을 바꾸지 않는다. 조합을 버리고 IME를 끈다(20.5절).
    if (!enabled) {
        AbandonComposition();
        if (auto service = Move(textInput_)) {
            service->Deactivate(*this);
        }

        return;
    }

    if (!textInput_) {
        ActivateTextInput();
    }
}

void CodeView::OnTextInputOwnerChanged(uint32 user, bool allowed) noexcept {
    if (!focused_ || user != focusUser_) {
        return;
    }

    if (!allowed) {
        // 초점을 잃을 때처럼 만들던 글자를 확정하고 끈다. 초점은 그대로다.
        if (auto service = Move(textInput_)) {
            service->Deactivate(*this);
        }

        EndComposition();
        return;
    }

    if (!textInput_) {
        ActivateTextInput();
    }
}

KeyReply CodeView::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (!focused_ || focusUser_ != key.user || !labels_) {
        return Element::OnKeyEvent(key);
    }

    // 조합 중의 키는 IME가 처리한다. 확정은 텍스트 입력 문맥으로 온다.
    if (composing_) {
        return KeyReply::Handled();
    }

    if (event.type == input::InputEventType::Text) {
        StringBuilder<> typed(allocator_);
        if (IsTypedCodePoint(event.codePoint) && !TypeBracket(event.codePoint) &&
            typed.TryAppendCodePoint(event.codePoint)) {
            ReplaceSelection(typed.View(), CodeEditKind::Typing);
        }

        return KeyReply::Handled();
    }

    if (event.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    using input::Key;
    const KeyChord& chord = key.chord;
    const bool extend = chord.shift;
    const bool command = (chord.control || chord.super) && !chord.alt;
    if (!chord.control && !chord.super && !chord.alt && KeyTypesText(event.key)) {
        // 곧 Text 사건으로 글자가 들어온다. 위 요소의 단축키가 받지 않게 삼킨다.
        return KeyReply::Handled();
    }

    switch (event.key) {
    case Key::A:
    case Key::C:
    case Key::X:
    case Key::V:
    case Key::Z:
    case Key::Y:
        return command ? OnCommandKey(event.key, chord.shift) : Element::OnKeyEvent(key);
    case Key::Slash:
        if (!command || !CanToggleComment()) {
            return Element::OnKeyEvent(key);
        }

        ToggleComment();
        break;
    case Key::F10:
        // Shift+F10은 caret 자리에 문맥 메뉴를 연다(22.7a절).
        if (!chord.shift || command || chord.alt) {
            return Element::OnKeyEvent(key);
        }

        if (const auto caret = CaretBox()) {
            ShowContextMenu({caret->min.x, caret->max.y}, FocusCause::Navigation);
        }

        break;
    case Key::Left:
    case Key::Right: {
        const bool forward = event.key == Key::Right;
        const CodeRange range = selection_.Range();
        if (command) {
            MoveCaret(WordStop(selection_.caret, forward), extend);
        } else if (!extend && !range.IsEmpty()) {
            MoveCaret(forward ? range.end : range.begin, false);
        } else {
            MoveCaret(Adjacent(selection_.caret, forward), extend);
        }

        break;
    }
    case Key::Up:
    case Key::Down: {
        const bool down = event.key == Key::Down;
        if (command) {
            SetScrollTop(scrollTop_ + (down ? lineHeight_ : -lineHeight_));
        } else {
            MoveLines(down ? 1 : -1, extend);
        }

        break;
    }
    case Key::PageUp:
    case Key::PageDown:
        if (command) {
            return Element::OnKeyEvent(key);
        }

        MovePage(event.key == Key::PageDown, extend);
        break;
    case Key::Home:
        MoveCaret(command ? CodePosition{} : HomeStop(), extend);
        break;
    case Key::End: {
        const usize line = selection_.caret.line;
        MoveCaret(command ? document_.End() : CodePosition{line, document_.Line(line).ByteCount()},
                  extend);
        break;
    }
    case Key::Insert:
        // Ctrl+Insert는 복사, Shift+Insert는 붙여 넣기다(UE SlateEditableTextLayout.cpp
        // 1199·1208행).
        if (command) {
            CopySelection(false);
        } else if (extend && !chord.alt) {
            PasteClipboard();
        } else {
            return Element::OnKeyEvent(key);
        }

        break;
    case Key::Backspace:
        // Alt+Backspace는 되돌리기, Shift까지 누르면 다시 하기다(UE 1217·1227행).
        if (chord.alt) {
            (void)RestoreHistory(extend);
            break;
        }

        if (command || readOnly_ || !EraseBracketPair()) {
            DeleteBackward(command);
        }

        break;
    case Key::Delete:
        // Shift+Delete는 고른 글을 잘라 낸다(UE 1164행).
        if (extend && !selection_.IsEmpty()) {
            CopySelection(true);
            break;
        }

        DeleteForward(command);
        break;
    case Key::Enter:
    case Key::NumpadEnter:
        if (chord.alt) {
            if (!apply_.IsBound()) {
                return Element::OnKeyEvent(key);
            }

            if (!event.repeat) {
                apply_.Execute();
            }

            break;
        }

        if (readOnly_ || command) {
            return Element::OnKeyEvent(key);
        }

        InsertNewLine();
        break;
    case Key::Tab:
        // Tab은 편집기가 쓰므로 키보드로 나가는 길은 Ctrl+Tab이다. 읽기 전용이면 Tab이 초점을
        // 옮긴다.
        if (chord.control && !chord.alt) {
            return KeyReply::Navigate(extend ? FocusDirection::Previous : FocusDirection::Next);
        }

        if (readOnly_ || chord.alt || chord.super) {
            return Element::OnKeyEvent(key);
        }

        PressTab(extend);
        break;
    default:
        return Element::OnKeyEvent(key);
    }

    return KeyReply::Handled();
}

KeyReply CodeView::OnCommandKey(input::Key key, bool shift) noexcept {
    using input::Key;
    switch (key) {
    case Key::A:
        SelectAll();
        break;
    case Key::C:
    case Key::X:
        CopySelection(key == Key::X);
        break;
    case Key::V:
        PasteClipboard();
        break;
    case Key::Z:
    case Key::Y:
        // 읽기 전용이면 되돌릴 것이 없다. 이 글을 만든 문서의 되돌리기가 받는다(UE
        // CanExecuteUndo).
        if (readOnly_) {
            return KeyReply::Unhandled();
        }

        (void)RestoreHistory(key == Key::Y || shift);
        break;
    default:
        return KeyReply::Unhandled();
    }

    return KeyReply::Handled();
}

input::MouseCursor CodeView::QueryMouseCursor(Vec2 position) const noexcept {
    const Optional<Vec2> local = LocalPoint(*this, position);
    return local && local->x < GutterWidth() ? input::MouseCursor::Arrow : input::MouseCursor::Text;
}

PointerReply CodeView::OnPointerEvent(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = LocalPoint(*this, event.position);
    if (!labels_ || !local) {
        return Element::OnPointerEvent(event);
    }

    // 조합 중 누름은 조합을 확정한 뒤 평소대로 처리한다(22.12절).
    if (composing_ && event.type == PointerEventType::Down) {
        CommitCompositionForPointer();
    }

    if (event.type == PointerEventType::Wheel) {
        return OnWheel(event);
    }

    if ((event.source == PointerSource::Mouse && event.button == input::MouseButton::Right) ||
        grab_.IsFrom(event)) {
        return OnRightPointer(event);
    }

    switch (event.type) {
    case PointerEventType::Down:
        if (event.source == PointerSource::Mouse && event.button != input::MouseButton::Left) {
            break;
        }

        if (!dragging_) {
            BeginDrag(event, *local);
            return {.handled = true, .capture = true};
        }

        return {.handled = true};
    case PointerEventType::Move:
        if (dragging_ && grip_.IsFrom(event)) {
            DragTo(*local);
            UpdateDragScroll(event.position);
            return {.handled = true};
        }

        hoverPoint_ = local;
        UpdateHover(local);
        break;
    case PointerEventType::Up:
    case PointerEventType::Cancel:
        if (dragging_ && grip_.IsFrom(event)) {
            if (event.type == PointerEventType::Up) {
                DragTo(*local);
            }

            EndDrag();
            return {.handled = true, .releaseCapture = true};
        }

        break;
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void CodeView::OnMouseLeave(uint32 user) noexcept {
    hoverPoint_.Reset();
    UpdateHover({});
    Element::OnMouseLeave(user);
}

void CodeView::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    if (dragging_ && grip_.Is(source, user, pointer)) {
        EndDrag();
    }

    if (grab_.Cancel(source, user, pointer)) {
        InvalidatePaint();
    }
}

PointerReply CodeView::OnWheel(const PointerEvent& event) noexcept {
    if (!math::IsFinite(event.wheel) || event.wheel == 0) {
        return {};
    }

    const ModifierKeys keys = ModifiersOf(*this, event.userId);
    if (keys.control) {
        const float size = math::Clamp(fontSize_ + (event.wheel > 0 ? FontSizeStep : -FontSizeStep),
                                       CodeMinFontSize, CodeMaxFontSize);
        if (size != fontSize_ && SetFontSize(size)) {
            fontSizeChanged_.ExecuteIfBound(size);
        }

        return {.handled = true};
    }

    // 끝이라 못 옮기면 바깥 스크롤로 넘긴다(22.7a절).
    if (keys.shift) {
        const float before = scrollLeft_;
        SetScrollLeft(scrollLeft_ - event.wheel * WheelScrollStep);
        return {.handled = scrollLeft_ != before};
    }

    const double before = scrollTop_;
    SetScrollTop(scrollTop_ - static_cast<double>(event.wheel * WheelScrollStep));
    return {.handled = scrollTop_ != before};
}

void CodeView::BeginDrag(const PointerEvent& event, Vec2 local) noexcept {
    // 다른 글자 칸이 선택이 바뀌기 전에 확정하게 초점을 먼저 받는다. 누른 자리는 이미 보이므로
    // 전 caret으로 스크롤하지 않는다.
    TakePointerFocus(*this, event.userId);
    followCaret_ = false;
    grip_ = PointerGrip::Of(event);
    dragging_ = true;
    const CodePosition at = PositionAt(local);
    dragUnit_ = local.x < GutterWidth()          ? DragUnit::FullLine
                : event.clickCount >= LineClicks ? DragUnit::Line
                : event.clickCount == WordClicks ? DragUnit::Word
                                                 : DragUnit::Character;
    if (ModifiersOf(*this, event.userId).shift) {
        // 고르기 시작한 자리에서 여기까지 넓힌다.
        if (dragUnit_ != DragUnit::FullLine) {
            dragUnit_ = DragUnit::Character;
        }

        if (!UnitAt(selection_.anchor, dragUnit_, dragOrigin_)) {
            dragOrigin_ = {selection_.anchor, selection_.anchor};
        }

        DragTo(local);
        return;
    }

    if (!UnitAt(at, dragUnit_, dragOrigin_)) {
        dragUnit_ = DragUnit::Character;
        dragOrigin_ = {at, at};
    }

    document_.BreakMerge();
    goalX_.Reset();
    // 줄 번호를 누르면 caret이 다음 줄 처음에 놓인다. 그 줄이 화면 밖이어도 스크롤하지 않는다.
    SetSelectionTo({dragOrigin_.begin, dragOrigin_.end}, dragUnit_ != DragUnit::FullLine);
}

void CodeView::DragTo(Vec2 local) noexcept {
    // 화면 밖을 가리키면 가장 가까운 보이는 자리다. 더 먼 곳은 스크롤하며 간다.
    const Vec2 size = GetGeometry().size;
    const float bottom = math::Max(0.0f, math::Min(size.y, viewSize_.y) - 1);
    const Vec2 inside{dragUnit_ == DragUnit::FullLine
                          ? local.x
                          : math::Clamp(local.x, GutterWidth(), math::Max(GutterWidth(), size.x)),
                      math::Clamp(local.y, 0.0f, bottom)};
    const CodePosition at = PositionAt(inside);
    CodeRange unit;
    if (!UnitAt(at, dragUnit_, unit)) {
        return;
    }

    const CodeSelection next =
        unit.begin < dragOrigin_.begin
            ? CodeSelection{dragOrigin_.end, unit.begin}
            : CodeSelection{dragOrigin_.begin,
                            dragOrigin_.end < unit.end ? unit.end : dragOrigin_.end};
    if (next != selection_) {
        document_.BreakMerge();
        goalX_.Reset();
        SetSelectionTo(next, dragUnit_ != DragUnit::FullLine);
    }
}

void CodeView::EndDrag() noexcept {
    dragging_ = false;
    dragUnit_ = DragUnit::Character;
    dragTimer_.Reset();
}

Vec2 CodeView::DragOvershoot(Vec2 local) const noexcept {
    const auto outside = [](float value, float low, float high) noexcept {
        return value < low ? value - low : value > high ? value - high : 0.0f;
    };
    const Vec2 size = GetGeometry().size;
    return {dragUnit_ == DragUnit::FullLine ? 0.0f : outside(local.x, GutterWidth(), size.x),
            outside(local.y, 0.0f, size.y)};
}

void CodeView::UpdateDragScroll(Vec2 window) noexcept {
    dragWindow_ = window;
    const Optional<Vec2> local = LocalPoint(*this, window);
    if (!local || DragOvershoot(*local) == Vec2{}) {
        dragTimer_.Reset();
        return;
    }

    if (dragTimer_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = SelfRef();
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateRaw(this, &CodeView::ContinueDragScroll));
    if (timer) {
        dragTimer_ = Move(timer.Value());
    }
}

void CodeView::ContinueDragScroll(double seconds) noexcept {
    const Optional<Vec2> local = LocalPoint(*this, dragWindow_);
    if (!dragging_ || !local) {
        return;
    }

    const Vec2 distance = DragOvershoot(*local) * (DragScrollRate * static_cast<float>(seconds));
    SetScrollTop(scrollTop_ + static_cast<double>(distance.y));
    SetScrollLeft(scrollLeft_ + distance.x);
    DragTo(*local);
}

PointerReply CodeView::OnRightPointer(const PointerEvent& event) noexcept {
    const Optional<Vec2> local = LocalPoint(*this, event.position);
    if (event.type == PointerEventType::Down) {
        if (grab_.IsPressed() || dragging_ || !local) {
            return {.handled = true};
        }

        TakePointerFocus(*this, event.userId);
        followCaret_ = false;
        // 선택 밖을 누르면 선택을 풀고 caret을 옮긴다. 선택 안이면 메뉴가 그 선택을 쓴다(22.7a절).
        const CodeRange range = selection_.Range();
        const CodePosition at = PositionAt(*local);
        if (range.IsEmpty() || at < range.begin || range.end < at) {
            MoveCaret(at, false);
        }

        return grab_.Press(event, *local);
    }

    if (!grab_.IsPressed()) {
        return {};
    }

    if (event.type == PointerEventType::Move) {
        const bool overflows = ContentHeight() > static_cast<double>(viewSize_.y);
        if (const auto dragged = grab_.Drag(event, GetGeometry(), overflows)) {
            const double before = scrollTop_;
            SetScrollTop(scrollTop_ - static_cast<double>(*dragged));
            grab_.Follow(static_cast<float>(before - scrollTop_));
            InvalidatePaint();
        }

        return grab_.HeldReply();
    }

    if (event.type != PointerEventType::Up && event.type != PointerEventType::Cancel) {
        return {.handled = true};
    }

    // 끌어 스크롤했으면 메뉴를 열지 않는다.
    const bool scrolled = grab_.IsScrolling();
    const PointerReply reply = grab_.Release(GetGeometry());
    const Vec2 size = GetGeometry().size;
    if (scrolled) {
        InvalidatePaint();
    } else if (event.type == PointerEventType::Up && local && local->x >= 0 && local->y >= 0 &&
               local->x <= size.x && local->y <= size.y) {
        ShowContextMenu(*local, FocusCause::Pointer);
    }

    return reply;
}

void CodeView::ShowContextMenu(Vec2 local, FocusCause cause) noexcept {
    if (auto opened = contextMenu_.Open(*this, shaper_, platform_, local, focusUser_, cause);
        !opened) {
        Log::Warning(LogCodeInput, "The code view menu could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

EditContextMenu::State CodeView::MenuState() noexcept {
    return {.canEdit = !readOnly_,
            .canUndo = !readOnly_ && !composing_ && document_.CanUndo(),
            .canCopy = true,
            .hasSelection = !selection_.IsEmpty()};
}

void CodeView::ExtendMenu(MenuBuilder& menu) noexcept {
    if (readOnly_) {
        return;
    }

    menu.BeginSection();
    if (apply_.IsBound()) {
        KeyChord chord;
        chord.key = input::Key::Enter;
        chord.alt = true;
        menu.AddEntry(ApplyChangesLabel,
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { apply_.ExecuteIfBound(); })},
                      chord);
    }

    KeyChord chord;
    chord.key = input::Key::Slash;
    chord.control = !platform_.commandIsSuper;
    chord.super = platform_.commandIsSuper;
    menu.AddEntry(ToggleCommentLabel,
                  {.execute = Delegate<void()>::CreateRaw(this, &CodeView::ToggleComment),
                   .canExecute = Delegate<bool()>::CreateRaw(this, &CodeView::CanToggleComment)},
                  chord);
}

void CodeView::RunMenuCommand(EditMenuCommand command) noexcept {
    switch (command) {
    case EditMenuCommand::Undo:
        (void)RestoreHistory(false);
        return;
    case EditMenuCommand::Cut:
    case EditMenuCommand::Copy:
        CopySelection(command == EditMenuCommand::Cut);
        return;
    case EditMenuCommand::Paste:
        PasteClipboard();
        return;
    case EditMenuCommand::Delete:
        ReplaceSelection({}, CodeEditKind::Separate);
        return;
    case EditMenuCommand::SelectAll:
        SelectAll();
        return;
    }
}

void CodeView::OnContextMenuClosed() noexcept {
    blink_.Restart(*this, focused_);
    // 초점이 편집기로 돌아오지 않았으면 미룬 초점 잃음을 처리한다.
    Application* app = Application::Find(*this);
    if (focused_ && (!app || app->GetFocus(focusUser_).Get() != this)) {
        HandleFocusLost(focusUser_);
    }
}

} // namespace rocks::ui
