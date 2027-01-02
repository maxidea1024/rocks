#include <UiFramework/Text/PlainLabel.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogSuggestionTextBox{"UiFramework.SuggestionTextBox"};

// label에서 typed와 같은 자리를 모두 강조한다(ASCII 대소문자 무시 — UE STextBlock HighlightText).
Result<void> HighlightTyped(TextLabel& label, Allocator& allocator, StringView typed) noexcept {
    const StringView text = label.GetText();
    Array<TextByteRange> ranges(allocator);
    for (usize at = 0; !typed.IsEmpty() && at < text.ByteCount();) {
        const usize next = text.SliceBytes(at, text.ByteCount() - at).Find(typed);
        if (next == StringView::NotFound) {
            break;
        }

        const usize begin = at + next;
        at = begin + typed.ByteCount();
        if (auto added = ranges.TryPushBack({begin, at}); !added) {
            return added;
        }
    }

    return label.SetHighlightRanges(ranges.View(), ColorRef::FromTheme(ThemeSlot::Highlight));
}

} // namespace

SuggestionTextBox::SuggestionTextBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                     Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      suggestions_(allocator), rows_(allocator), original_(allocator) {
}

SuggestionTextBox::~SuggestionTextBox() noexcept = default;

Result<void> SuggestionTextBox::Initialize(Args&& args) noexcept {
    if (box_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0 ||
        !math::IsFinite(args.listHeight) || args.listHeight < 0 ||
        !math::IsFinite(args.listMinWidth) || args.listMinWidth < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : NormalFontSize;
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    auto anchor = MenuAnchor::MakeContextAnchor(allocator_);
    if (!box || !anchor) {
        return Result<void>::Failure(!box ? box.Error() : anchor.Error());
    }

    auto built = box.Value()->Initialize(args.text, fontSize_);
    if (built) {
        built = TryAddChild(box.Value());
    }

    if (built) {
        built = TryAddChild(anchor.Value());
    }

    if (!built) {
        return built;
    }

    box_ = box.Value();
    anchor_ = anchor.Value();
    listFont_ = args.listFont ? *args.listFont : FontStyle{.size = fontSize_};
    listHeight_ = args.listHeight;
    listMinWidth_ = args.listMinWidth;
    toolTipFor_ = Move(args.toolTipFor);
    commitOnSelect_ = args.commitOnSuggestionSelected;
    revertOnEscape_ = args.revertTextOnEscape;
    onKeyPreview_ = Move(args.onKeyPreview);
    onShowingSuggestions_ = Move(args.onShowingSuggestions);
    onShowingHistory_ = Move(args.onShowingHistory);
    onTextChanged_ = Move(args.onTextChanged);
    onTextCommitted_ = Move(args.onTextCommitted);
    // 팝업은 초점을 뺏지 않고(Open), 바깥 누름을 가로채지 않는다(상자 누름이 그대로 간다).
    anchor_->SetCloseOnOutsidePress(false);
    anchor_->SetPlacement(args.listPlacement);
    anchor_->SetMenuFactory(
        MenuAnchor::MenuFactory::CreateLambda([this]() noexcept { return MakeList(); }));
    EditableText& editor = box_->Editor();
    editor.SetSelectAllTextOnCommit(args.selectAllTextOnCommit);
    editor.SetRevertTextOnEscape(args.revertTextOnEscape);
    editor.SetOnKeyPreview(Delegate<KeyReply(const KeyEvent&)>::CreateLambda(
        [this](const KeyEvent& key) noexcept { return PreviewKey(key); }));
    editor.SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [this](StringView text) noexcept { HandleTextChanged(text); }));
    editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept {
            // 편집기의 확정(Enter·초점 잃음 — 마우스로 밖을 누른 때 포함)이다.
            CloseList();
            onTextCommitted_.ExecuteIfBound(text, reason);
        }));
    return Result<void>::Success();
}

void SuggestionTextBox::SetEditorText(StringView text) noexcept {
    // 고름이 상자 글자를 바꾸는 동안 들어오는 글자 바뀜은 무시한다(UE IgnoreUIUpdate).
    ignoreChanges_ = true;
    if (auto set = box_->Editor().SetText(text); !set) {
        Log::Warning(LogSuggestionTextBox, "The suggestion text could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }

    ignoreChanges_ = false;
}

void SuggestionTextBox::HandleTextChanged(StringView text) noexcept {
    if (ignoreChanges_) {
        return;
    }

    onTextChanged_.ExecuteIfBound(text);
    if (!box_) {
        return;
    }

    // 콜백이 SetText로 글자를 바꿨을 수 있다 — 지금 글자로 이어 간다(text는 낡았을 수 있다).
    String current(allocator_);
    if (auto copied = current.TryAssign(GetText()); !copied) {
        Log::Warning(LogSuggestionTextBox, "The typed text could not be read: {Error}",
                     ErrorCodeName(copied.Error()));
        CloseList();
        return;
    }

    text = current.View();
    selected_ = -1;
    if (auto copied = original_.TryAssign(text); !copied) {
        Log::Warning(LogSuggestionTextBox, "The typed text could not be remembered: {Error}",
                     ErrorCodeName(copied.Error()));
    }

    // 빈 글자는 콜백 없이 닫는다(UE 371행).
    if (text.IsEmpty() || !onShowingSuggestions_) {
        CloseList();
        return;
    }

    suggestions_.Clear();
    onShowingSuggestions_.Execute(text, suggestions_);
    if (suggestions_.IsEmpty()) {
        CloseList();
        return;
    }

    ShowList();
}

void SuggestionTextBox::ShowList() noexcept {
    // 목록이 바뀌면 다시 만든다(팝업 내용은 열 때 만든다).
    if (anchor_->IsOpen()) {
        anchor_->Close();
    }

    if (auto opened = anchor_->Open(); !opened) {
        Log::Warning(LogSuggestionTextBox, "The suggestion list could not open: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

void SuggestionTextBox::CloseList() noexcept {
    if (anchor_ && anchor_->IsOpen()) {
        anchor_->Close();
    }

    rows_.Clear();
    selected_ = -1;
}

void SuggestionTextBox::ApplySelection() noexcept {
    SetEditorText(selected_ >= 0 ? suggestions_[static_cast<usize>(selected_)].View()
                                 : original_.View());
    UpdateRowHighlight();
    RevealSelection();
}

void SuggestionTextBox::RevealSelection() noexcept {
    const SharedPtr<ScrollView> list = list_.Lock();
    if (list && selected_ >= 0 && static_cast<usize>(selected_) < rows_.Size()) {
        // 방금 연 목록은 아직 배치 전이다 — 다음 배치에서 맞춘다.
        list->RequestScrollIntoView(rows_[static_cast<usize>(selected_)],
                                    ScrollIntoViewAlignment::Nearest);
    }
}

void SuggestionTextBox::CommitSuggestion(usize index) noexcept {
    if (index >= suggestions_.Size()) {
        return;
    }

    String text(allocator_);
    if (auto copied = text.TryAssign(suggestions_[index].View()); !copied) {
        Log::Warning(LogSuggestionTextBox, "The suggestion could not be committed: {Error}",
                     ErrorCodeName(copied.Error()));
        return;
    }

    SetEditorText(text.View());
    CloseList();
    onTextCommitted_.ExecuteIfBound(text.View(), TextCommitReason::Enter);
}

KeyReply SuggestionTextBox::PreviewKey(const KeyEvent& key) noexcept {
    if (onKeyPreview_ && onKeyPreview_.Execute(key)) {
        return KeyReply::Handled();
    }

    if (key.input.type != input::InputEventType::KeyDown) {
        return KeyReply::Unhandled();
    }

    const input::Key pressed = key.input.key;
    const bool open = anchor_->IsOpen() && !suggestions_.IsEmpty();
    const auto count = static_cast<int32>(suggestions_.Size());
    if (open) {
        switch (pressed) {
        case input::Key::Up:
            selected_ = selected_ < 0 ? count - 1 : selected_ - 1;
            ApplySelection();
            return KeyReply::Handled();
        case input::Key::Down:
            selected_ = selected_ < count - 1 ? selected_ + 1 : -1;
            ApplySelection();
            return KeyReply::Handled();
        case input::Key::Tab:
            // 고른 제안이 없으면 첫 제안을 고르기만 한다(UE 253행).
            if (selected_ >= 0) {
                CommitSuggestion(static_cast<usize>(selected_));
            } else {
                selected_ = 0;
                ApplySelection();
            }

            return KeyReply::Handled();
        case input::Key::Enter:
            if (commitOnSelect_ && selected_ >= 0) {
                CommitSuggestion(static_cast<usize>(selected_));
                return KeyReply::Handled();
            }

            return KeyReply::Unhandled();
        case input::Key::Escape:
            // revertTextOnEscape면 팝업만 닫고 편집기가 초점 받은 때의 글자로 되돌린다.
            if (revertOnEscape_) {
                CloseList();
                return KeyReply::Unhandled();
            }

            SetEditorText(original_.View());
            CloseList();
            return KeyReply::Handled();
        default:
            return KeyReply::Unhandled();
        }
    }

    // 닫혀 있으면 ↑·↓가 이력을 연다(UE 264행 — ↑ 마지막·↓ 처음).
    if ((pressed == input::Key::Up || pressed == input::Key::Down) && onShowingHistory_) {
        suggestions_.Clear();
        onShowingHistory_.Execute(suggestions_);
        if (suggestions_.IsEmpty()) {
            return KeyReply::Unhandled();
        }

        if (auto copied = original_.TryAssign(GetText()); !copied) {
            Log::Warning(LogSuggestionTextBox, "The typed text could not be remembered: {Error}",
                         ErrorCodeName(copied.Error()));
        }

        ShowList();
        selected_ = pressed == input::Key::Up ? static_cast<int32>(suggestions_.Size()) - 1 : 0;
        ApplySelection();
        return KeyReply::Handled();
    }

    return KeyReply::Unhandled();
}

Result<SharedPtr<Element>> SuggestionTextBox::MakeList() noexcept {
    // 목록은 열 때마다 만들므로 만들 때 테마 값을 읽는다(행 내용 "SuggestionTextBox.RowPadding"·판
    // 여백 "SuggestionTextBox.PopupPadding" — Docs/Design/UiToolkit 42장).
    const Vec4 rowPadding = FindMetric(SuggestionRowPaddingMetric);
    const float popupPadding = FindMetric(SuggestionPopupPaddingMetric);
    auto border = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto cap = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    if (!border || !cap || !scroll || !column) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    rows_.Clear();
    for (usize i = 0; i < suggestions_.Size(); ++i) {
        auto label =
            MakeStyledLabel(allocator_, shaper_, Text::FromValue(suggestions_[i].View()), listFont_);
        auto row = SharedPtr<Frame>::TryMake(allocator_, allocator_);
        auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
        if (!label || !row || !button) {
            return Result<SharedPtr<Element>>::Failure(!label ? label.Error()
                                                              : ErrorCode::OutOfMemory);
        }

        if (auto marked = HighlightTyped(*label.Value(), allocator_, original_.View()); !marked) {
            Log::Warning(LogSuggestionTextBox, "The suggestion match could not be shown: {Error}",
                         ErrorCodeName(marked.Error()));
        }

        label.Value()->SetVisibility(Visibility::HitTestInvisible);
        auto built = button.Value()->Construct({.content = label.Value(),
                                                .style = NoBorderButtonStyle(),
                                                .contentPadding = rowPadding,
                                                .focusable = false});
        if (built) {
            built = row.Value()->Construct({.content = button.Value()});
        }

        if (built && toolTipFor_) {
            built = SetTextToolTip(*row.Value(), allocator_, shaper_,
                                   toolTipFor_.Execute(suggestions_[i].View()));
        }

        if (built) {
            built = column.Value()->TryAddChild(row.Value());
        }

        if (built) {
            built = rows_.TryPushBack(row.Value());
        }

        if (!built) {
            return Result<SharedPtr<Element>>::Failure(built.Error());
        }

        button.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this, i]() noexcept {
            // 누른 제안을 상자에 넣고, commitOnSuggestionSelected면 확정한다.
            if (commitOnSelect_) {
                CommitSuggestion(i);
                return;
            }

            if (i < suggestions_.Size()) {
                String text(allocator_);
                if (text.TryAssign(suggestions_[i].View())) {
                    SetEditorText(text.View());
                }
            }

            CloseList();
        }));
    }

    auto built =
        cap.Value()->SetSizeRange({listMinWidth_, 0}, {NumericLimits<float>::Max(),
                                                      math::Max(listHeight_, SuggestionListMaxHeight)});
    if (built && listHeight_ > 0) {
        built = cap.Value()->SetHeightOverride(listHeight_);
    }

    // 최대 높이를 넘는 목록은 스크롤한다(UE SListView).
    if (built) {
        built = scroll.Value()->Construct({.content = column.Value()});
    }

    if (built) {
        built = cap.Value()->TryAddChild(scroll.Value());
    }

    if (built) {
        built = border.Value()->Construct(
            {.content = cap.Value(),
             .padding = {popupPadding, popupPadding, popupPadding, popupPadding}});
    }

    if (built) {
        built = border.Value()->SetStyleBrush(
            FindStyle<ComboButtonStyle>(ComboButtonStyleName, DefaultComboButtonStyle())
                .menuBorder);
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    list_ = WeakPtr<ScrollView>(scroll.Value());
    UpdateRowHighlight();
    return Result<SharedPtr<Element>>::Success(border.Value());
}

void SuggestionTextBox::UpdateRowHighlight() noexcept {
    for (usize i = 0; i < rows_.Size(); ++i) {
        const bool chosen = static_cast<int32>(i) == selected_;
        auto styled = rows_[i]->SetStyleBrush(chosen ? StyleBrush::Color(ThemeSlot::Select)
                                                     : StyleBrush::None());
        if (!styled) {
            Log::Warning(LogSuggestionTextBox,
                         "The suggestion row could not be highlighted: {Error}",
                         ErrorCodeName(styled.Error()));
        }
    }
}

Result<void> SuggestionTextBox::SetText(StringView text) noexcept {
    if (!box_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    CloseList();
    ignoreChanges_ = true;
    auto set = box_->Editor().SetText(text);
    ignoreChanges_ = false;
    return set;
}

StringView SuggestionTextBox::GetText() const noexcept {
    return box_ ? box_->Editor().GetText() : StringView{};
}

bool SuggestionTextBox::IsShowingSuggestions() const noexcept {
    return anchor_ && anchor_->IsOpen();
}

Span<const String> SuggestionTextBox::Suggestions() const noexcept {
    return suggestions_.View();
}

int32 SuggestionTextBox::SelectedSuggestion() const noexcept {
    return selected_;
}

EditableTextBox* SuggestionTextBox::Box() const noexcept {
    return box_.Get();
}

Element* SuggestionTextBox::SuggestionRow(usize index) const noexcept {
    return IsShowingSuggestions() && index < rows_.Size() ? rows_[index].Get() : nullptr;
}

Result<void> SuggestionTextBox::SetErrorReporter(SharedPtr<ErrorReporter> reporter) noexcept {
    return box_ ? box_->SetErrorReporter(Move(reporter))
                : Result<void>::Failure(ErrorCode::NotReady);
}

Vec2 SuggestionTextBox::ComputeDesiredSize(float) const noexcept {
    return box_ ? box_->SlotDesiredSize() : Vec2{};
}

Result<void> SuggestionTextBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!box_) {
        return Result<void>::Success();
    }

    // 팝업 anchor는 상자 전체를 덮어 목록이 상자 바로 아래에 열린다.
    auto arranged = box_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
    if (arranged) {
        arranged = anchor_->ArrangeInSlot(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui
