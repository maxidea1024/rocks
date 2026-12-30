#include "CodeFindBar.h"

#include <ToolElements/Editing/EditPaint.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <ToolElements/Code/CodeIcons.h>
#include <ToolElements/Code/CodeView.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeFind{"ToolElements.Code"};
constexpr TextLiteral FindHint =
    Loc("ToolElements.CodeEditor.FindHint", "Find", {.note = "Verb. Hint of an empty text box."});
constexpr TextLiteral ReplaceHint = Loc("ToolElements.CodeEditor.ReplaceHint", "Replace With",
                                        {.note = "Hint of an empty text box."});
constexpr TextLiteral MatchCaseToolTip =
    Loc("ToolElements.CodeEditor.MatchCase", "Match Case (Alt+C)");
constexpr TextLiteral WholeWordToolTip =
    Loc("ToolElements.CodeEditor.WholeWord", "Match Whole Word (Alt+W)");
constexpr TextLiteral ReplaceLabel =
    Loc("ToolElements.CodeEditor.Replace", "Replace", {.note = "Verb. Button."});
constexpr TextLiteral ReplaceToolTip =
    Loc("ToolElements.CodeEditor.ReplaceToolTip", "Replace the selected match and find the next.");
constexpr TextLiteral ReplaceAllLabel =
    Loc("ToolElements.CodeEditor.ReplaceAll", "Replace All", {.note = "Verb. Button."});
constexpr TextLiteral ReplaceAllToolTip =
    Loc("ToolElements.CodeEditor.ReplaceAllToolTip", "Replace every match in the document.");
constexpr TextLiteral GoToLineLabel = Loc("ToolElements.CodeEditor.GoToLine", "Go to Line");
constexpr TextLiteral LineNumberError =
    Loc("ToolElements.CodeEditor.LineNumberError", "Enter a line number.");

bool IsAllDigits(StringView text) noexcept {
    for (usize i = 0; i < text.ByteCount(); ++i) {
        if (text.Data()[i] < '0' || text.Data()[i] > '9') {
            return false;
        }
    }

    return !text.IsEmpty();
}

uint32 ToShownCount(usize value) noexcept {
    return static_cast<uint32>(math::Min(value, usize{NumericLimits<uint32>::Max()}));
}

} // namespace

CodeFindBar::CodeFindBar(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform,
                         SharedPtr<CodeView> view) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      view_(Move(view)) {
}

CodeFindBar::~CodeFindBar() noexcept {
    // 부품이 밖에서 붙잡혀 있어도 사라진 칸을 부르지 않게 한다.
    if (view_) {
        view_->SetOnSearchChanged({});
    }

    for (const Toggle* toggle : {&matchCase_, &wholeWord_}) {
        if (toggle->box) {
            toggle->box->SetOnChanged({});
        }
    }

    if (close_) {
        close_->SetOnClicked({});
    }

    if (lineNumber_) {
        lineNumber_->Editor().SetOnTextChanged({});
    }

    if (search_) {
        search_->ResetCallbacks();
    }

    for (const SharedPtr<ActionButton>* button : {&replace_, &replaceAll_}) {
        if (*button) {
            // 비우면 메뉴 단추가 되므로 아무것도 하지 않는 콜백을 준다.
            (*button)->SetOnClicked(Delegate<void()>::CreateLambda([]() noexcept {}));
        }
    }
}

Result<void> CodeFindBar::Initialize(Delegate<void(uint32)>&& onClose) noexcept {
    if (search_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto search = SharedPtr<SearchBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!search) {
        return Result<void>::Failure(search.Error());
    }

    auto made = search.Value()->Initialize(
        {.hint = FindHint,
         .delayChanges = false,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda(
             [this](StringView) noexcept { SearchAsTyped(); }),
         .onSearch = Delegate<void(bool)>::CreateRaw(this, &CodeFindBar::Step)});
    if (made) {
        made = TryAddChild(search.Value());
    }

    if (made) {
        made = MakeToggle(matchCase_, icons::CodeMatchCase, MatchCaseToolTip,
                          &CodeSearchOptions::matchCase);
    }

    if (made) {
        made = MakeToggle(wholeWord_, icons::CodeWholeWord, WholeWordToolTip,
                          &CodeSearchOptions::wholeWord);
    }

    if (!made) {
        return made;
    }

    auto replacement = MakeBox(ReplaceHint);
    auto replace = MakeButton(ReplaceLabel, ReplaceToolTip, &CodeFindBar::Replace);
    auto replaceAll = MakeButton(ReplaceAllLabel, ReplaceAllToolTip, &CodeFindBar::ReplaceAll);
    auto label = MakePlainLabel(allocator_, shaper_, GoToLineLabel, NormalFontSize);
    if (!replacement || !replace || !replaceAll || !label) {
        return Result<void>::Failure(!replacement  ? replacement.Error()
                                     : !replace    ? replace.Error()
                                     : !replaceAll ? replaceAll.Error()
                                                   : label.Error());
    }

    if (auto added = TryAddChild(label.Value()); !added) {
        return added;
    }

    auto lineNumber = MakeBox(GoToLineLabel);
    if (!lineNumber) {
        return Result<void>::Failure(lineNumber.Error());
    }

    if (auto close = MakeClose(); !close) {
        return close;
    }

    lineNumber.Value()->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([this](StringView) noexcept {
            if (lineNumber_->HasError()) {
                (void)lineNumber_->SetError(Text());
            }
        }));
    search_ = Move(search.Value());
    replacement_ = Move(replacement.Value());
    replace_ = Move(replace.Value());
    replaceAll_ = Move(replaceAll.Value());
    lineLabel_ = Move(label.Value());
    lineNumber_ = Move(lineNumber.Value());
    closed_ = Move(onClose);
    view_->SetOnSearchChanged(Delegate<void()>::CreateRaw(this, &CodeFindBar::OnSearchChanged));
    return Result<void>::Success();
}

void CodeFindBar::SetOnClose(Delegate<void(uint32)>&& onClose) noexcept {
    closed_ = Move(onClose);
}

Result<void> CodeFindBar::MakeToggle(Toggle& toggle, VectorImageKey image, const Text& toolTip,
                                     bool CodeSearchOptions::* option) noexcept {
    auto box = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!box || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    toggle = {box.Value(), icon.Value(), image};
    icon.Value()->SetDesiredSize(icons::Icon16);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    ShowToggle(toggle, false);
    auto made = box.Value()->SetThemeCheckBoxStyle(TransparentCheckBoxStyleName,
                                                   DefaultTransparentCheckBoxStyle);
    if (made) {
        made = box.Value()->TryAddChild(icon.Value());
    }

    if (made) {
        made = SetTextToolTip(*box.Value(), allocator_, shaper_, toolTip);
    }

    if (made) {
        made = TryAddChild(box.Value());
    }

    if (made) {
        box.Value()->SetOnChanged(Delegate<void(CheckState)>::CreateLambda(
            [this, &toggle, option](CheckState state) noexcept {
                SetOption(toggle, option, state == CheckState::Checked);
            }));
    }

    return made;
}

Result<SharedPtr<ActionButton>>
CodeFindBar::MakeButton(const Text& text, const Text& toolTip,
                        void (CodeFindBar::*run)() noexcept) noexcept {
    auto button = SharedPtr<ActionButton>::TryMake(allocator_, allocator_, shaper_);
    if (!button) {
        return button;
    }

    auto made = button.Value()->Initialize(
        {.text = text.Clone(), .onClicked = Delegate<void()>::CreateRaw(this, run)});
    if (made) {
        made = SetTextToolTip(*button.Value(), allocator_, shaper_, toolTip);
    }

    if (made) {
        made = TryAddChild(button.Value());
    }

    return made ? Move(button) : Result<SharedPtr<ActionButton>>::Failure(made.Error());
}

Result<SharedPtr<EditableTextBox>> CodeFindBar::MakeBox(const Text& hint) noexcept {
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!box) {
        return box;
    }

    auto made = box.Value()->Initialize({}, NormalFontSize);
    if (made) {
        made = box.Value()->Editor().SetHintText(hint);
    }

    if (made) {
        made = TryAddChild(box.Value());
    }

    return made ? Move(box) : Result<SharedPtr<EditableTextBox>>::Failure(made.Error());
}

Result<void> CodeFindBar::MakeClose() noexcept {
    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!button || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(icons::Icon16);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto made =
        icon.Value()->SetStyleBrush(StyleBrush::SvgForeground(icons::CloseSmall, icons::Icon16));
    if (made) {
        made = button.Value()->Construct(
            {.content = icon.Value(),
             .onClicked = Delegate<void()>::CreateLambda(
                 [this]() noexcept { closed_.ExecuteIfBound(close_->ActivatingUser()); })});
    }

    if (made) {
        made = button.Value()->SetThemeStyle(SimpleButtonStyleName, SimpleButtonStyle);
    }

    if (made) {
        made = SetTextToolTip(*button.Value(), allocator_, shaper_, CommonText::Close);
    }

    if (made) {
        made = TryAddChild(button.Value());
    }

    if (made) {
        close_ = Move(button.Value());
    }

    return made;
}

CodeFindMode CodeFindBar::Mode() const noexcept {
    return mode_;
}

void CodeFindBar::SetMode(CodeFindMode mode, uint32 user) noexcept {
    const bool finds = mode == CodeFindMode::Find || mode == CodeFindMode::Replace;
    const auto show = [](Element& element, bool visible) noexcept {
        element.SetVisibility(visible ? Visibility::Visible : Visibility::Collapsed);
    };
    // 이미 열린 칸에 글을 넣는 중이면 그 글을 선택으로 덮지 않는다.
    const bool typing =
        (mode_ == CodeFindMode::Find || mode_ == CodeFindMode::Replace) &&
        (search_->Box()->Editor().IsFocused() || replacement_->Editor().IsFocused());
    mode_ = mode;
    show(*search_, finds);
    show(*matchCase_.box, finds);
    show(*wholeWord_.box, finds);
    show(*close_, mode != CodeFindMode::Closed);
    show(*replacement_, mode == CodeFindMode::Replace);
    show(*replace_, mode == CodeFindMode::Replace);
    show(*replaceAll_, mode == CodeFindMode::Replace);
    show(*lineLabel_, mode == CodeFindMode::GoToLine);
    show(*lineNumber_, mode == CodeFindMode::GoToLine);
    InvalidateLayout();

    if (finds) {
        if (!typing) {
            (void)FillFrom(view_->Selection().Range());
        }

        (void)ApplySearch();
    } else if (mode == CodeFindMode::GoToLine) {
        ShowLineNumber();
    }

    view_->SetShowMatches(finds);
    Application* app = Application::Find(*this);
    if (mode == CodeFindMode::Closed || !app) {
        return;
    }

    EditableText& editor = finds ? search_->Box()->Editor() : lineNumber_->Editor();
    if (auto focused = app->SetFocus(user, editor, FocusCause::Direct); !focused) {
        Log::Warning(LogCodeFind, "The code find bar could not take focus: {Error}",
                     ErrorCodeName(focused.Error()));
    }

    editor.SelectAllText();
}

void CodeFindBar::Step(bool forward) noexcept {
    if (search_->GetText().IsEmpty()) {
        (void)FillFrom(view_->Selection().Range());
    }

    if (ApplySearch()) {
        (void)view_->SelectMatch(forward ? CodeSearchStep::Next : CodeSearchStep::Previous);
    }
}

void CodeFindBar::FindSelected() noexcept {
    const CodeRange selected = view_->Selection().Range();
    const Optional<CodeRange> word =
        selected.IsEmpty() ? view_->WordAt(selected.begin) : Optional<CodeRange>{selected};
    if (!word || !FillFrom(*word) || !ApplySearch()) {
        return;
    }

    // caret의 단어를 찾을 때는 그 단어부터 세어 다음으로 간다.
    if (selected.IsEmpty()) {
        view_->Select({word->begin, word->end});
    }

    (void)view_->SelectMatch(CodeSearchStep::Next);
}

bool CodeFindBar::FillFrom(const CodeRange& range) noexcept {
    if (range.IsEmpty() || range.begin.line != range.end.line) {
        return false;
    }

    const StringView text =
        view_->Document()
            .Line(range.begin.line)
            .SliceBytes(range.begin.column, range.end.column - range.begin.column);
    if (text == search_->GetText()) {
        return true;
    }

    auto set = search_->SetText(text);
    if (!set) {
        Log::Warning(LogCodeFind, "The selected text could not be searched: {Error}",
                     ErrorCodeName(set.Error()));
    }

    return static_cast<bool>(set);
}

bool CodeFindBar::ApplySearch() noexcept {
    if (auto set = view_->SetSearch(search_->GetText(), options_); !set) {
        Log::Warning(LogCodeFind, "The code could not be searched: {Error}",
                     ErrorCodeName(set.Error()));
        return false;
    }

    OnSearchChanged();
    return view_->Search().Count() > 0;
}

void CodeFindBar::SearchAsTyped() noexcept {
    if (ApplySearch()) {
        (void)view_->SelectMatch(CodeSearchStep::Nearest);
    }
}

void CodeFindBar::SetOption(const Toggle& toggle, bool CodeSearchOptions::* option,
                            bool enabled) noexcept {
    options_.*option = enabled;
    ShowToggle(toggle, enabled);
    SearchAsTyped();
}

void CodeFindBar::ShowToggle(const Toggle& toggle, bool enabled) noexcept {
    const ThemeSlot color = enabled ? ThemeSlot::PrimaryHover : ThemeSlot::Foreground;
    auto shown = toggle.icon->SetStyleBrush(StyleBrush::Svg(toggle.image, icons::Icon16, color));
    if (shown) {
        shown = toggle.box->SetState(enabled ? CheckState::Checked : CheckState::Unchecked);
    }

    if (!shown) {
        Log::Warning(LogCodeFind, "A code search option could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void CodeFindBar::OnSearchChanged() noexcept {
    const bool editable = !view_->IsReadOnly();
    replace_->SetEnabled(editable);
    replaceAll_->SetEnabled(editable);

    Optional<SearchResultInfo> result;
    if (!search_->GetText().IsEmpty()) {
        const CodeSearch& search = view_->Search();
        const Optional<usize> index = search.IndexOf(view_->Selection().Range());
        result = SearchResultInfo{.current = index ? ToShownCount(*index + 1) : 0,
                                  .total = ToShownCount(search.Count())};
    }

    const bool same =
        static_cast<bool>(result) == static_cast<bool>(shown_) &&
        (!result || (result->current == shown_->current && result->total == shown_->total));
    if (!same) {
        shown_ = result;
        search_->SetSearchResult(result);
    }
}

void CodeFindBar::Replace() noexcept {
    if (view_->IsReadOnly()) {
        return;
    }

    const CodeRange range = view_->Selection().Range();
    if (!view_->Search().IndexOf(range)) {
        (void)view_->SelectMatch(CodeSearchStep::Nearest);
        return;
    }

    const StringView text = replacement_->Editor().GetText();
    const CodeReplacement edit[] = {{range, text}};
    const CodePosition after{range.begin.line, range.begin.column + text.ByteCount()};
    if (auto replaced = view_->ReplaceMany(edit, CodeSelection::At(after)); !replaced) {
        Log::Error(LogCodeFind, "The match was not replaced: {Error}",
                   ErrorCodeName(replaced.Error()));
        return;
    }

    (void)view_->SelectMatch(CodeSearchStep::Next);
}

void CodeFindBar::ReplaceAll() noexcept {
    const CodeSearch& search = view_->Search();
    if (view_->IsReadOnly() || search.Count() == 0) {
        return;
    }

    const StringView text = replacement_->Editor().GetText();
    Array<CodeReplacement> edits(allocator_);
    auto replaced = edits.TryReserve(search.Count());
    for (usize i = 0; replaced && i < search.Count(); ++i) {
        replaced = edits.TryPushBack(CodeReplacement{search.Match(i), text});
    }

    // caret은 같은 글자 앞에 남는다. 바뀌는 글 가운데였으면 그 앞이다.
    CodePosition after = view_->Selection().Range().begin;
    const usize column = after.column;
    for (usize i = search.FirstFrom({after.line, 0}); i < search.Count(); ++i) {
        const CodeRange match = search.Match(i);
        if (match.begin.line != after.line || match.begin.column >= column) {
            break;
        }

        if (match.end.column > column) {
            after.column -= column - match.begin.column;
            break;
        }

        after.column = after.column + text.ByteCount() - search.Query().ByteCount();
    }

    if (replaced) {
        replaced = view_->ReplaceMany(edits.View(), CodeSelection::At(after));
    }

    if (!replaced) {
        Log::Error(LogCodeFind, "The matches were not replaced: {Error}",
                   ErrorCodeName(replaced.Error()));
    }
}

void CodeFindBar::ShowLineNumber() noexcept {
    StringBuilder<> number(allocator_);
    auto shown = number.TryAppendFormat("{}", view_->Selection().caret.line + 1);
    if (shown) {
        shown = lineNumber_->Editor().SetText(number.View());
    }

    if (shown) {
        shown = lineNumber_->SetError(Text());
    }

    if (!shown) {
        Log::Warning(LogCodeFind, "The line number could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void CodeFindBar::GoToLine(uint32 user) noexcept {
    const StringView text = lineNumber_->Editor().GetText().TrimAscii();
    if (!IsAllDigits(text)) {
        if (auto shown = lineNumber_->SetError(LineNumberError); !shown) {
            Log::Warning(LogCodeFind, "The line number error could not be shown: {Error}",
                         ErrorCodeName(shown.Error()));
        }

        return;
    }

    // 읽지 못할 만큼 큰 수도 마지막 줄이다.
    const usize count = view_->Document().LineCount();
    const auto number = TryParseUInt64(text);
    const uint64 line = number ? math::Clamp(number.Value(), uint64{1}, uint64{count}) : count;
    view_->Select(CodeSelection::At({static_cast<usize>(line - 1), 0}));
    closed_.ExecuteIfBound(user);
}

bool CodeFindBar::IsComposing() const noexcept {
    return search_->Box()->Editor().IsComposing() || replacement_->Editor().IsComposing() ||
           lineNumber_->Editor().IsComposing();
}

bool CodeFindBar::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                    KeyChord chord) noexcept {
    return (event.type == input::InputEventType::KeyDown && !IsComposing() &&
            HandleKey(user, event, chord)) ||
           Element::OnPreviewKeyChord(user, event, chord);
}

bool CodeFindBar::HandleKey(uint32 user, const input::InputEvent& event,
                            const KeyChord& chord) noexcept {
    using input::Key;
    if (chord.control || chord.super) {
        return false;
    }

    const bool finds = mode_ == CodeFindMode::Find || mode_ == CodeFindMode::Replace;
    if (chord.alt) {
        if (!finds || chord.shift || event.repeat) {
            return false;
        }

        if (event.key == Key::C) {
            SetOption(matchCase_, &CodeSearchOptions::matchCase, !options_.matchCase);
            return true;
        }

        if (event.key == Key::W) {
            SetOption(wholeWord_, &CodeSearchOptions::wholeWord, !options_.wholeWord);
            return true;
        }

        return false;
    }

    if (event.key != Key::Enter && event.key != Key::NumpadEnter) {
        return false;
    }

    if (search_->Box()->Editor().IsFocused()) {
        Step(!chord.shift);
        return true;
    }

    if (replacement_->Editor().IsFocused()) {
        Replace();
        return true;
    }

    if (lineNumber_->Editor().IsFocused()) {
        if (!event.repeat) {
            GoToLine(user);
        }

        return true;
    }

    return false;
}

template <typename Visit>
void CodeFindBar::VisitRows(Visit&& visit) const noexcept {
    if (mode_ == CodeFindMode::Find || mode_ == CodeFindMode::Replace) {
        Element* const trailing[] = {matchCase_.box.Get(), wholeWord_.box.Get(), close_.Get()};
        visit(Row{.fill = search_.Get(), .trailing = trailing});
    }

    if (mode_ == CodeFindMode::Replace) {
        Element* const trailing[] = {replace_.Get(), replaceAll_.Get()};
        visit(Row{.fill = replacement_.Get(), .trailing = trailing});
    }

    if (mode_ == CodeFindMode::GoToLine) {
        Element* const trailing[] = {close_.Get()};
        visit(Row{.leading = lineLabel_.Get(), .fill = lineNumber_.Get(), .trailing = trailing});
    }
}

float CodeFindBar::Gap() const noexcept {
    return view_->Style().findBarGap;
}

Vec2 CodeFindBar::ComputeDesiredSize(float) const noexcept {
    const float gap = Gap();
    Vec2 size{0, gap};
    VisitRows([&](const Row& row) noexcept {
        Vec2 wanted = row.fill->GetDesiredSize();
        const auto add = [&](const Element& element) noexcept {
            const Vec2 part = element.GetDesiredSize();
            wanted = {wanted.x + gap + part.x, math::Max(wanted.y, part.y)};
        };
        if (row.leading) {
            add(*row.leading);
        }

        for (const Element* element : row.trailing) {
            add(*element);
        }

        size = {math::Max(size.x, wanted.x + 2 * gap), size.y + wanted.y + gap};
    });
    return mode_ == CodeFindMode::Closed ? Vec2{} : size;
}

Result<void> CodeFindBar::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float gap = Gap();
    float top = gap;
    auto arranged = Result<void>::Success();
    VisitRows([&](const Row& row) noexcept {
        float height = row.fill->GetDesiredSize().y;
        if (row.leading) {
            height = math::Max(height, row.leading->GetDesiredSize().y);
        }

        for (const Element* element : row.trailing) {
            height = math::Max(height, element->GetDesiredSize().y);
        }

        if (arranged) {
            arranged = ArrangeRow(row, top, height);
        }

        top += height + gap;
    });
    return arranged;
}

Result<void> CodeFindBar::ArrangeRow(const Row& row, float top, float height) noexcept {
    const float gap = Gap();
    const auto place = [&](Element& element, float x, Vec2 size) noexcept {
        const float y = top + math::Floor((height - size.y) * 0.5f);
        return element.ArrangeIfNeeded(GetGeometry().MakeChild(size, {1, 0, 0, 1, x, y}, {}, {}));
    };
    float left = gap;
    if (row.leading) {
        const Vec2 size = row.leading->GetDesiredSize();
        if (auto placed = place(*row.leading, left, size); !placed) {
            return placed;
        }

        left += size.x + gap;
    }

    float right = GetGeometry().size.x - gap;
    for (usize i = row.trailing.Size(); i > 0; --i) {
        Element& element = *row.trailing[i - 1];
        const Vec2 size = element.GetDesiredSize();
        right -= size.x;
        if (auto placed = place(element, right, size); !placed) {
            return placed;
        }

        right -= gap;
    }

    return place(*row.fill, left, {math::Max(0.0f, right - left), row.fill->GetDesiredSize().y});
}

Result<void> CodeFindBar::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    return PaintSolid(list, geometry, {{0, 0}, geometry.size},
                      view_->Style().findBar.Resolve(list.Theme(), list.ColorContext()), layer);
}

SearchBox& CodeFindBar::Search() const noexcept {
    return *search_;
}

EditableTextBox& CodeFindBar::Replacement() const noexcept {
    return *replacement_;
}

EditableTextBox& CodeFindBar::LineNumber() const noexcept {
    return *lineNumber_;
}

CheckBox& CodeFindBar::MatchCase() const noexcept {
    return *matchCase_.box;
}

CheckBox& CodeFindBar::WholeWord() const noexcept {
    return *wholeWord_.box;
}

ActionButton& CodeFindBar::ReplaceButton(bool all) const noexcept {
    return all ? *replaceAll_ : *replace_;
}

Button& CodeFindBar::CloseButton() const noexcept {
    return *close_;
}

} // namespace rocks::ui
