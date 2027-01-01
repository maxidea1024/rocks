// RichText의 읽기 전용 선택·복사 부분이다(Docs/Design/UiToolkit 27.8절): 선택 구간·단위, 키
// (Ctrl+A·C·Insert·Esc), 문맥 메뉴(Copy·Select All), 복사 글자(객체 자리는 alt).
#include <UiFramework/Text/RichText/RichText.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/WordAt.h>

#include "RichTextObjectText.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogRichTextSelection{"UiFramework.RichText"};
// 초점이 없을 때 선택 바탕 불투명도다(27.8절 — 흐리게 남긴다).
constexpr float RichTextUnfocusedSelectionOpacity = 0.5f;
// 두 번 누름은 단어, 세 번 누름은 문단이다.
constexpr uint8 RichTextWordClickCount = 2;
constexpr uint8 RichTextParagraphClickCount = 3;
// 편집 텍스트 스타일 키다(선택 바탕 색 — UE SelectionBackgroundColor).
constexpr StringView RichTextSelectionStyleName = "NormalEditableText";

// 명령 단축키 표시다(Cmd인지는 호스트가 Platform으로 알린다).
KeyChord RichTextCommandChord(input::Key key, bool super) noexcept {
    KeyChord chord;
    chord.key = key;
    chord.super = super;
    chord.control = !super;
    return chord;
}

Delegate<bool()> RichTextMenuEnabled(bool enabled) noexcept {
    return Delegate<bool()>::CreateLambda([enabled]() noexcept { return enabled; });
}

} // namespace

void RichText::SetSelectable(bool selectable) noexcept {
    if (selectable == selectable_) {
        return;
    }

    selectable_ = selectable;
    selecting_ = false;
    if (!selectable) {
        ClearSelection();
    }
}

bool RichText::IsSelectable() const noexcept {
    return selectable_;
}

void RichText::SetPlatform(const Platform& platform) noexcept {
    platform_ = platform;
    clipboardWarned_ = false;
}

void RichText::GetSelection(usize& begin, usize& end) const noexcept {
    begin = selectionAnchor_ < selectionCaret_ ? selectionAnchor_ : selectionCaret_;
    end = selectionAnchor_ < selectionCaret_ ? selectionCaret_ : selectionAnchor_;
}

Result<void> RichText::Select(usize begin, usize end) noexcept {
    if (!selectable_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (begin > end || end > plain_.View().ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SetSelectionPoints(SnapToCluster(begin), SnapToCluster(end));
    return Result<void>::Success();
}

void RichText::SelectAll() noexcept {
    if (selectable_) {
        SetSelectionPoints(0, plain_.View().ByteCount());
    }
}

void RichText::ClearSelection() noexcept {
    SetSelectionPoints(selectionCaret_, selectionCaret_);
}

Optional<StringView> RichText::ObjectAlternateAt(usize at) const noexcept {
    // 객체는 자리 순서로 있다.
    usize low = 0;
    usize high = objects_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (objects_[middle].byte < at) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == objects_.Size() || objects_[low].byte != at) {
        return {};
    }

    const ObjectRecord& object = objects_[low];
    return altText_.View().SliceBytes(object.altOffset, object.altLength);
}

Result<void> RichText::SelectedText(String& out) const noexcept {
    usize begin = 0;
    usize end = 0;
    GetSelection(begin, end);
    String text(allocator_);
    // 객체 자리(U+FFFC)는 그 객체의 alt로 바꾼다(원문의 진짜 U+FFFC는 객체가 아니라 글자다).
    usize copied = begin;
    for (const ObjectRecord& object : objects_) {
        if (object.byte < begin || object.byte + RichTextObjectText.ByteCount() > end) {
            continue;
        }

        auto appended = text.TryAppend(plain_.View().SliceBytes(copied, object.byte - copied));
        if (appended) {
            appended =
                text.TryAppend(altText_.View().SliceBytes(object.altOffset, object.altLength));
        }

        if (!appended) {
            return appended;
        }

        copied = object.byte + RichTextObjectText.ByteCount();
    }

    if (auto appended = text.TryAppend(plain_.View().SliceBytes(copied, end - copied)); !appended) {
        return appended;
    }

    out = Move(text);
    return Result<void>::Success();
}

Result<void> RichText::CopySelection() noexcept {
    usize begin = 0;
    usize end = 0;
    GetSelection(begin, end);
    if (begin == end) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!platform_.writeClipboardText) {
        if (!clipboardWarned_) {
            clipboardWarned_ = true;
            Log::Warning(LogRichTextSelection,
                         "Rich text has no clipboard writer (SetPlatform); the selection was not "
                         "copied");
        }

        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String text(allocator_);
    if (auto made = SelectedText(text); !made) {
        return made;
    }

    auto written = platform_.writeClipboardText(text.View());
    if (!written) {
        Log::Warning(LogRichTextSelection, "The rich text selection could not be copied: {Error}",
                     ErrorCodeName(written.Error()));
    }

    return written;
}

bool RichText::IsContextMenuOpen() const noexcept {
    return contextMenuOpen_;
}

usize RichText::PointerOffset(Vec2 window) const noexcept {
    AffineTransform2D inverse;
    if (!label_ || !label_->GetGeometry().render.TryInverse(inverse)) {
        return selectionCaret_;
    }

    return SnapToCluster(label_->HitText(inverse.Apply(window)));
}

usize RichText::SnapToCluster(usize offset) const noexcept {
    usize best = 0;
    if (!label_) {
        return best;
    }

    for (const text::TextCluster& cluster : label_->ShapedClusters()) {
        if (cluster.byteEnd > offset) {
            break;
        }

        best = cluster.byteEnd;
    }

    return best;
}

bool RichText::UnitAt(usize offset, SelectionUnit unit, usize& begin, usize& end) const noexcept {
    const StringView text = plain_.View();
    const usize length = text.ByteCount();
    if (unit == SelectionUnit::Cluster || offset > length) {
        return false;
    }

    if (unit == SelectionUnit::Paragraph) {
        // 강제 줄바꿈 사이다(줄바꿈 자체·CRLF의 CR은 넣지 않는다).
        begin = offset;
        while (begin > 0 && text.Data()[begin - 1] != '\n') {
            --begin;
        }

        end = offset;
        while (end < length && text.Data()[end] != '\n') {
            ++end;
        }

        if (end > begin && text.Data()[end - 1] == '\r') {
            --end;
        }

        return true;
    }

    Array<usize> breaks(allocator_);
    if (!shaper_ || !shaper_->FindWordBoundaries(text, breaks) || breaks.IsEmpty()) {
        return false;
    }

    return FindWordAt(text, breaks.View(), offset, begin, end);
}

void RichText::SetSelectionPoints(usize anchor, usize caret) noexcept {
    selectionAnchor_ = anchor;
    selectionCaret_ = caret;
    UpdateSelectionPaint();
}

void RichText::ExtendUnitSelection(usize begin, usize end) noexcept {
    // 처음 고른 단위보다 앞이면 처음 단위의 끝에서 앞으로, 아니면 시작에서 뒤로 넓힌다(편집
    // 텍스트와 같다).
    if (begin < unitBegin_) {
        SetSelectionPoints(unitEnd_, begin);
    } else {
        SetSelectionPoints(unitBegin_, end > unitEnd_ ? end : unitEnd_);
    }
}

void RichText::UpdateSelectionPaint() noexcept {
    if (!label_) {
        return;
    }

    usize begin = 0;
    usize end = 0;
    GetSelection(begin, end);
    const ColorRef color =
        FindStyle<EditableTextStyle>(RichTextSelectionStyleName, DefaultEditableTextStyle())
            .selection;
    const float opacity = focusCount_ != 0 ? 1.0f : RichTextUnfocusedSelectionOpacity;
    if (auto set = label_->SetSelectionRange(begin, end, color, opacity); !set) {
        Log::Warning(LogRichTextSelection, "The rich text selection could not be shown: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

void RichText::BeginSelection(const PointerEvent& event, usize offset) noexcept {
    const Application* app = Application::Find(*this);
    const bool shift = app && app->IsShiftDown(event.userId);
    selecting_ = true;
    selectionUnit_ = event.clickCount >= RichTextParagraphClickCount ? SelectionUnit::Paragraph
                     : event.clickCount == RichTextWordClickCount    ? SelectionUnit::Word
                                                                     : SelectionUnit::Cluster;
    usize begin = 0;
    usize end = 0;
    if (selectionUnit_ != SelectionUnit::Cluster && UnitAt(offset, selectionUnit_, begin, end)) {
        unitBegin_ = begin;
        unitEnd_ = end;
        SetSelectionPoints(begin, end);
        return;
    }

    selectionUnit_ = SelectionUnit::Cluster;
    SetSelectionPoints(shift ? selectionAnchor_ : offset, offset);
}

bool RichText::SupportsKeyboardFocus() const noexcept {
    return selectable_;
}

bool RichText::IsTabStop() const noexcept {
    return selectionTabStop_;
}

void RichText::SetSelectionTabStop(bool stop) noexcept {
    selectionTabStop_ = stop;
}

KeyReply RichText::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (!selectable_ || event.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const KeyChord& chord = key.chord;
    const bool command = (chord.control || chord.super) && !chord.alt;
    usize begin = 0;
    usize end = 0;
    GetSelection(begin, end);
    switch (event.key) {
    case input::Key::A:
        if (!command) {
            break;
        }

        SelectAll();
        return KeyReply::Handled();
    case input::Key::C:
        if (!command) {
            break;
        }

        (void)CopySelection();
        return KeyReply::Handled();
    case input::Key::Insert:
        if (!chord.control || chord.shift || chord.alt) {
            break;
        }

        (void)CopySelection();
        return KeyReply::Handled();
    case input::Key::Escape:
        if (begin == end) {
            break;
        }

        ClearSelection();
        return KeyReply::Handled();
    case input::Key::F10: {
        if (!chord.shift || command || chord.alt) {
            break;
        }

        // Shift+F10은 선택 자리에 문맥 메뉴를 연다(Windows 관례 — 편집 텍스트와 같다).
        const Result<Vec2> at = label_ ? label_->CaretPosition(begin, false)
                                       : Result<Vec2>::Failure(ErrorCode::NotReady);
        rightUser_ = key.user;
        (void)OpenContextMenu(at ? at.Value() : Vec2{}, FocusCause::Navigation);
        return KeyReply::Handled();
    }
    default:
        break;
    }

    return Element::OnKeyEvent(key);
}

void RichText::OnFocusReceived(uint32) noexcept {
    ++focusCount_;
    UpdateSelectionPaint();
}

void RichText::OnFocusLost(uint32) noexcept {
    if (focusCount_ != 0) {
        --focusCount_;
    }

    UpdateSelectionPaint();
}

PointerReply RichText::OnRightPointer(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Down) {
        if (rightPressed_ || !selectable_) {
            return {};
        }

        // 선택 밖을 누르면 선택을 지운다(선택 안이면 메뉴가 그 선택을 쓴다).
        usize begin = 0;
        usize end = 0;
        GetSelection(begin, end);
        const usize at = PointerOffset(event.position);
        if (begin != end && (at < begin || at > end)) {
            ClearSelection();
        }

        rightPressed_ = true;
        rightPointer_ = event.pointerId;
        rightUser_ = event.userId;
        return {.handled = true, .capture = true};
    }

    if (!rightPressed_) {
        return {};
    }

    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
        rightPressed_ = false;
        AffineTransform2D inverse;
        const Vec2 size = GetGeometry().size;
        if (event.type == PointerEventType::Up && GetGeometry().render.TryInverse(inverse)) {
            const Vec2 local = inverse.Apply(event.position);
            if (local.IsFinite() && local.x >= 0 && local.y >= 0 && local.x <= size.x &&
                local.y <= size.y) {
                (void)OpenContextMenu(local, FocusCause::Pointer);
            }
        }

        return {.handled = true, .releaseCapture = true};
    }

    return {.handled = true};
}

Result<void> RichText::OpenContextMenu(Vec2 local, FocusCause cause) noexcept {
    if (!selectable_ || !shaper_ || !Application::Find(*this)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!contextAnchor_) {
        // 보이지 않는 자리 anchor다(26.9절). 생성기·통지는 이 요소를 raw로 부른다(소멸자가
        // DisconnectMenu로 끊는다).
        auto made = MenuAnchor::MakeContextAnchor(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateRaw(this, &RichText::MakeContextMenu));
        made.Value()->SetOnOpenChanged(
            Delegate<void(bool)>::CreateRaw(this, &RichText::OnContextMenuOpenChanged));
        contextAnchor_ = Move(made.Value());
    }

    if (contextMenuOpen_) {
        contextAnchor_->Close();
    }

    // 링크 초점 자식은 자식 끝에 있어야 한다(HitTestChildren) — anchor는 그 앞에 끼운다.
    if (contextAnchor_->Parent() != this) {
        const usize at = ChildCount() >= links_.Size() ? ChildCount() - links_.Size() : 0;
        if (auto added = TryInsertChild(at, contextAnchor_); !added) {
            return added;
        }
    }

    auto placed =
        contextAnchor_->ArrangeIfNeeded(GetGeometry().MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (!placed) {
        (void)Element::RemoveChild(*contextAnchor_);
        return placed;
    }

    contextMenuOpen_ = true;
    auto opened = contextAnchor_->OpenAt(local, rightUser_, cause);
    if (!opened || !contextAnchor_->IsOpen()) {
        contextMenuOpen_ = false;
        (void)Element::RemoveChild(*contextAnchor_);
        if (!opened) {
            return opened;
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Result<void>::Success();
}

Result<SharedPtr<Element>> RichText::MakeContextMenu() noexcept {
    if (!contextAnchor_ || !shaper_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = MenuContext::ForElement(allocator_, *this, shaper_, *contextAnchor_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    usize begin = 0;
    usize end = 0;
    GetSelection(begin, end);
    MenuBuilder menu(context.Value(), contextAnchor_.Get());
    menu.AddEntry(
        CommonText::Copy,
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept { (void)CopySelection(); }),
         .canExecute = RichTextMenuEnabled(begin != end)},
        RichTextCommandChord(input::Key::C, platform_.commandIsSuper));
    menu.AddEntry(CommonText::SelectAll,
                  {.execute = Delegate<void()>::CreateRaw(this, &RichText::SelectAll)},
                  RichTextCommandChord(input::Key::A, platform_.commandIsSuper));
    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

void RichText::OnContextMenuOpenChanged(bool open) noexcept {
    if (open) {
        return;
    }

    contextMenuOpen_ = false;
    // 자리 anchor는 열린 동안만 자식이다.
    if (contextAnchor_ && contextAnchor_->Parent() == this) {
        (void)Element::RemoveChild(*contextAnchor_);
    }

    InvalidatePaint();
}

} // namespace rocks::ui
