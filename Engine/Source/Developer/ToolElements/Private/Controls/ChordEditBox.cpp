#include <ToolElements/Controls/ChordEditBox.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogChordEdit{"ToolElements.ChordEditBox"};
// 충돌 팝업 문구다(UE SChordEditBox — "{Chord} is already bound to {Command}").
constexpr TextLiteral ConflictText =
    Loc("ToolElements.ChordEditBox.Conflict", "{Chord} is already bound to {Command}");
// 편집 중 빈 칸에 기본값이 있을 때의 안내다(UE "Default: {0}").
constexpr TextLiteral ChordDefaultText =
    Loc("ToolElements.ChordEditBox.DefaultFormat", "Default: {Chord}",
        {.note = "Hint while editing an empty shortcut slot that has a default shortcut."});
// 칸 바탕 외곽선 두께·아이콘 크기다(모양 값 — 여백·반경은 테마 키 "ChordEditBox.*").
constexpr float ChordBoxOutline = 1.0f;
constexpr Vec2 ChordIconSize{16.0f, 16.0f};

bool IsModifierKey(input::Key key) noexcept {
    return KeyModifierBit(key) != 0;
}

// 누르고 있는 보조 키 글자다("Ctrl+Shift+" — FormatKeyChord와 같은 순서).
Result<void> AppendHeld(const KeyChord& held, String& out) noexcept {
    const StringView parts[] = {held.control ? StringView("Ctrl+") : StringView(),
                                held.alt ? StringView("Alt+") : StringView(),
                                held.shift ? StringView("Shift+") : StringView(),
                                held.super ? StringView("Super+") : StringView()};
    for (StringView part : parts) {
        auto appended = out.TryAppend(part);
        if (!appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

void SetModifier(KeyChord& chord, input::Key key, bool down) noexcept {
    switch (key) {
    case input::Key::LeftShift:
    case input::Key::RightShift:
        chord.shift = down;
        break;
    case input::Key::LeftControl:
    case input::Key::RightControl:
        chord.control = down;
        break;
    case input::Key::LeftAlt:
    case input::Key::RightAlt:
        chord.alt = down;
        break;
    case input::Key::LeftSuper:
    case input::Key::RightSuper:
        chord.super = down;
        break;
    default:
        break;
    }
}

} // namespace

ChordEditBox::ChordEditBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : MenuAnchor(allocator), allocator_(allocator), shaper_(Move(shaper)), text_(allocator) {
}

ChordEditBox::~ChordEditBox() noexcept = default;

Result<void> ChordEditBox::Initialize(float fontSize) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(fontSize) || fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    auto label = MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), fontSize);
    auto clear = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto clearIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto sized = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    if (!label || !clear || !clearIcon || !row || !box || !sized) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    clearIcon.Value()->SetDesiredSize(ChordIconSize);
    clearIcon.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = clearIcon.Value()->SetStyleBrush(
        StyleBrush::SvgForeground(icons::CloseSmall, ChordIconSize));
    // 지우기 버튼: 테두리 없음, 여백 (2, 0), 초점 받지 않음(UE Icons.X·NoBorder).
    if (built) {
        built = clear.Value()->Construct(
            {.content = clearIcon.Value(), .style = NoBorderButtonStyle(), .focusable = false});
    }

    if (built) {
        built = clear.Value()->SetSlotPlacement(
            {.padding = FindMetric(ChordEditBoxClearPaddingMetric)});
    }

    StackPanel::SlotArgs slots[2] = {
        {.size = Fill(1.0f), .align = StackAlignment::Center, .content = label.Value()},
        {.align = StackAlignment::Center, .content = clear.Value()}};
    if (built) {
        built = row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 2)});
    }

    const float radius = FindMetric(ChordEditBoxCornerRadiusMetric);
    if (built) {
        built = box.Value()->SetStyleBrush(StyleBrush::RoundedBox(
            ThemeSlot::Input, radius, ThemeSlot::InputOutline, ChordBoxOutline));
    }

    if (built) {
        built = box.Value()->SetPadding(FindMetric(ChordEditBoxPaddingMetric));
    }

    if (built) {
        box_ = box.Value().Get();
        cornerRadius_ = radius;
    }

    if (built) {
        built = box.Value()->TryAddChild(row.Value());
    }

    if (built) {
        built = sized.Value()->SetWidthOverride(ChordEditWidth);
    }

    if (built) {
        built = sized.Value()->TryAddChild(box.Value());
    }

    if (built) {
        built = Construct(
            {.content = sized.Value(), .makeMenu = MenuFactory::CreateLambda([this]() noexcept {
                                           return MakeConflictPanel();
                                       })});
    }

    if (!built) {
        return built;
    }

    // 버튼 바탕은 칸 바탕이 맡는다(누름 표시는 편집 상태 글자).
    if (auto styled = SetStyle(ButtonStyle{}); !styled) {
        return styled;
    }

    clear.Value()->SetOnClicked(Delegate<void()>::CreateLambda([this]() noexcept {
        if (auto cleared = Assign({}); !cleared) {
            Log::Warning(LogChordEdit, "Clearing the shortcut failed: {Error}",
                         ErrorCodeName(cleared.Error()));
        }
    }));
    SetOnOpenChanged(Delegate<void(bool)>::CreateLambda([this](bool open) noexcept {
        // 팝업이 Override 없이 닫히면 바꾸지 않고 편집을 끝낸다(UE 272–278행).
        if (!open && editing_) {
            EndEditing();
        }
    }));
    label_ = label.Value();
    clear_ = clear.Value();
    Refresh();
    return Result<void>::Success();
}

Result<void> ChordEditBox::Bind(BindingManager& bindings, const CommandSet& context, Guid command,
                                uint32 slot) noexcept {
    if (!context.Find(command) || slot > CommandSecondarySlot) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bindings_ = &bindings;
    context_ = &context;
    command_ = command;
    slot_ = slot;
    Refresh();
    return Result<void>::Success();
}

const CommandInfo* ChordEditBox::Command() const noexcept {
    return context_ ? context_->Find(command_) : nullptr;
}

KeyChord ChordEditBox::CurrentChord() const noexcept {
    const CommandInfo* info = Command();
    if (!info || !bindings_) {
        return {};
    }

    const CommandChords chords = bindings_->Chords(*info);
    return slot_ == CommandPrimarySlot ? chords.primary : chords.secondary;
}

bool ChordEditBox::IsEditing() const noexcept {
    return editing_;
}

Optional<KeyChord> ChordEditBox::PendingChord() const noexcept {
    return pending_;
}

Button* ChordEditBox::ClearButton() const noexcept {
    return clear_.Get();
}

Frame* ChordEditBox::BoxFrame() const noexcept {
    return box_;
}

Button* ChordEditBox::OverrideButton() const noexcept {
    return IsOpen() ? override_.Get() : nullptr;
}

void ChordEditBox::ShowText(const Text& text, bool hint) noexcept {
    if (!label_) {
        return;
    }

    if (auto shaped = BindPlainLabel(*label_, shaper_, BlankIfEmpty(text),
                                     hint ? ChordHintFontSize : fontSize_);
        !shaped) {
        Log::Warning(LogChordEdit, "The shortcut text could not be shaped: {Error}",
                     ErrorCodeName(shaped.Error()));
    }

    // 테마 전경색(비활성·밝은 테마를 따른다), 힌트는 불투명도만 낮춘다(UE 0.25).
    label_->SetColor(ColorRef{ColorSource::Foreground});
    if (auto faded = label_->SetRenderOpacity(hint ? ChordHintOpacity : 1.0f); !faded) {
        Log::Warning(LogChordEdit, "The shortcut hint opacity could not be set: {Error}",
                     ErrorCodeName(faded.Error()));
    }
}

Result<void> ChordEditBox::BuildText(String& keys, Text& shown, bool& hint) const noexcept {
    hint = false;
    if (!editing_) {
        auto formatted = FormatKeyChord(CurrentChord(), keys);
        if (!formatted) {
            return formatted;
        }

        if (!keys.IsEmpty()) {
            shown = Text::FromValue(keys.View());
            return formatted;
        }

        // 바인딩이 없으면 힌트를 보인다(UE OnGetChordInputHintText — 편집 중이 아닐 때).
        hint = true;
        shown = ChordTypeHint;
        return formatted;
    }

    // 편집 중: 누르는 보조 키, 없으면 힌트(기본값이 있으면 "Default: …").
    auto built = AppendHeld(held_, keys);
    if (!built) {
        return built;
    }

    if (!keys.IsEmpty()) {
        shown = Text::FromValue(keys.View());
        return built;
    }

    hint = true;
    const CommandInfo* info = Command();
    const KeyChord fallback = !info                         ? KeyChord{}
                              : slot_ == CommandPrimarySlot ? info->defaults.primary
                                                            : info->defaults.secondary;
    if (fallback == KeyChord{}) {
        shown = ChordTypeHint;
        return built;
    }

    built = FormatKeyChord(fallback, keys);
    if (built) {
        shown = ChordDefaultText.Format({{"Chord", Text::FromValue(keys.View())}});
    }

    return built;
}

void ChordEditBox::Refresh() noexcept {
    if (!label_) {
        return;
    }

    String keys(allocator_);
    Text shown;
    bool hint = false;
    if (auto built = BuildText(keys, shown, hint); !built) {
        Log::Warning(LogChordEdit, "The shortcut text could not be built: {Error}",
                     ErrorCodeName(built.Error()));
    }

    // 접근 글자는 chord 글자다(힌트는 화면에만 — 비면 "Unbound").
    text_.Clear();
    if (auto stored = hint ? Result<void>::Success() : text_.TryAssign(keys.View()); !stored) {
        Log::Warning(LogChordEdit, "The shortcut accessible text could not be stored: {Error}",
                     ErrorCodeName(stored.Error()));
    }

    ShowText(shown, hint);
    if (clear_) {
        // 편집 중이 아니고 바인딩이 있을 때만 보인다(없으면 자리 유지 — UE 179–191행).
        clear_->SetVisibility(!editing_ && CurrentChord() != KeyChord{} ? Visibility::Visible
                                                                        : Visibility::Hidden);
    }
}

Text ChordEditBox::DefaultAccessibleText() const noexcept {
    if (text_.IsEmpty()) {
        return ChordUnboundText;
    }

    return Text::FromValue(text_.View());
}

void ChordEditBox::OnActivated() noexcept {
    if (!editing_) {
        BeginEditing();
    }
}

void ChordEditBox::BeginEditing() noexcept {
    if (!bindings_ || !Command()) {
        return;
    }

    editing_ = true;
    held_ = {};
    pending_.Reset();
    clash_.Reset();
    if (Application* app = Application::Find(*this)) {
        (void)app->SetFocus(ActivatingUser(), *this, FocusCause::Pointer);
    }

    Refresh();
}

void ChordEditBox::EndEditing() noexcept {
    editing_ = false;
    held_ = {};
    pending_.Reset();
    clash_.Reset();
    Refresh();
}

bool ChordEditBox::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                     KeyChord chord) noexcept {
    if (!editing_ || event.type != input::InputEventType::KeyDown || IsOpen()) {
        return MenuAnchor::OnPreviewKeyChord(user, event, chord);
    }

    editUser_ = user;

    // 편집 중에는 모든 키를 받는다(Tab·Escape·Enter도 단축키다 — UE). 보조 키만이면 표시만 바꾼다.
    if (IsModifierKey(event.key)) {
        held_ = chord;
        held_.key = input::Key::None;
        SetModifier(held_, event.key, true);
        Refresh();
        return true;
    }

    if (!event.repeat) {
        Accept(chord);
    }

    return true;
}

KeyReply ChordEditBox::OnKeyEvent(const KeyEvent& key) noexcept {
    // 충돌 팝업이 열려 있으면 Escape(뒤로)는 팝업 닫기다(MenuAnchor — 단축키가 아니다).
    if (editing_ && !IsOpen()) {
        if (key.input.type == input::InputEventType::KeyUp && IsModifierKey(key.input.key)) {
            SetModifier(held_, key.input.key, false);
            Refresh();
        }

        return KeyReply::Handled();
    }

    return MenuAnchor::OnKeyEvent(key);
}

void ChordEditBox::OnFocusLost(uint32 user) noexcept {
    // 초점을 잃으면 편집을 취소한다(충돌 팝업이 열려 있으면 팝업이 끝을 정한다).
    if (editing_ && !IsOpen()) {
        EndEditing();
    }

    MenuAnchor::OnFocusLost(user);
}

void ChordEditBox::Accept(KeyChord chord) noexcept {
    // 키보드 chord만 받는다(마우스·패드는 BindingManager가 거부한다).
    if (!bindings_ || !context_ || chord.key == input::Key::None) {
        return;
    }

    const Optional<CommandChordMatch> match = bindings_->FindByChord(chord, *context_);
    const CommandInfo* info = Command();
    if (match && info && match->command == command_ && match->slot != slot_) {
        // 같은 명령의 다른 칸: 충돌이 아니다(UE OnChordTyped). 두 칸이 같아질 수 없으므로 그 칸을
        // 비우고 이 칸으로 옮긴다(34.6절).
        if (auto moved = bindings_->Reassign(*info, match->slot, *info, slot_, chord); !moved) {
            Log::Warning(LogChordEdit, "The shortcut could not be moved between slots: {Error}",
                         ErrorCodeName(moved.Error()));
        }

        EndEditing();
        return;
    }

    if (match && match->command != command_) {
        // 충돌: 확정하지 않고 팝업을 초점과 함께 연다(UE SChordEditor 210–264행, SetIsOpen(true,
        // true) — 키보드로 Override에 닿는다).
        pending_ = chord;
        clash_ = match;
        if (auto opened = OpenFocused(editUser_, FocusCause::Navigation); !opened) {
            Log::Warning(LogChordEdit, "The shortcut conflict popup could not open: {Error}",
                         ErrorCodeName(opened.Error()));
            EndEditing();
        }

        return;
    }

    if (auto assigned = Assign(chord); !assigned) {
        Log::Warning(LogChordEdit, "The shortcut could not be assigned: {Error}",
                     ErrorCodeName(assigned.Error()));
    }

    EndEditing();
}

Result<void> ChordEditBox::Assign(KeyChord chord) noexcept {
    const CommandInfo* info = Command();
    if (!info || !bindings_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = bindings_->SetChord(*info, slot_, chord);
    Refresh();
    return set;
}

Result<void> ChordEditBox::ConfirmOverride() noexcept {
    if (!pending_ || !clash_ || !bindings_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 명령에서 같은 chord가 든 칸만 비우고 이 칸에 넣는다(그 명령의 다른 칸은 그대로 — UE
    // 250–258행). 한 번에 적용하고 알림도 한 번이다(34.5절).
    const CommandInfo* other = clash_->set ? clash_->set->Find(clash_->command) : nullptr;
    const CommandInfo* info = Command();
    auto assigned = other && info
                        ? bindings_->Reassign(*other, clash_->slot, *info, slot_, pending_.Value())
                        : Result<void>::Failure(ErrorCode::NotFound);
    pending_.Reset();
    clash_.Reset();
    editing_ = false;
    Close();
    Refresh();
    return assigned;
}

void ChordEditBox::ApplyStyles(const UiHostServices& host) noexcept {
    MenuAnchor::ApplyStyles(host);
    if (!box_ || !clear_) {
        return;
    }

    Result<void> applied = Result<void>::Success();
    const Vec4 padding = host.Metric(ChordEditBoxPaddingMetric);
    if (box_->GetPadding() != padding) {
        applied = box_->SetPadding(padding);
    }

    const float radius = host.Metric(ChordEditBoxCornerRadiusMetric);
    if (applied && radius != cornerRadius_) {
        applied = box_->SetStyleBrush(StyleBrush::RoundedBox(
            ThemeSlot::Input, radius, ThemeSlot::InputOutline, ChordBoxOutline));
        if (applied) {
            cornerRadius_ = radius;
        }
    }

    const Vec4 clearPadding = host.Metric(ChordEditBoxClearPaddingMetric);
    const SlotPlacement* placement = clear_->GetSlotPlacement();
    if (applied && (!placement || placement->padding != clearPadding)) {
        SlotPlacement next = placement ? *placement : SlotPlacement{};
        next.padding = clearPadding;
        applied = clear_->SetSlotPlacement(next);
    }

    if (!applied) {
        Log::Warning(LogChordEdit, "The shortcut box theme values could not be applied: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<SharedPtr<Element>> ChordEditBox::MakeConflictPanel() noexcept {
    if (!pending_ || !clash_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    // 충돌 문구는 명령 이름 Text를 넣은 서식이라 그 창의 언어로 풀린다(chord 글자는 키 이름).
    const CommandInfo* other = clash_->set ? clash_->set->Find(clash_->command) : nullptr;
    String keys(allocator_);
    auto written = FormatKeyChord(pending_.Value(), keys);
    Text message;
    if (written) {
        // 문구 allocator 실패는 Fatal이라 Format 결과는 늘 유효하다.
        const Text chord = Text::FromValue(keys.View());
        const Text command = other ? BlankIfEmpty(other->label) : Text::FromValue(StringView());
        message = ConflictText.Format({{"Chord", chord}, {"Command", command}});
    }

    auto warning = written ? MakePlainLabel(allocator_, shaper_, message, fontSize_)
                           : Result<SharedPtr<TextLabel>>::Failure(written.Error());
    auto overrideText = MakePlainLabel(allocator_, shaper_, ChordOverrideLabel, fontSize_);
    auto check = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto buttonRow = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    auto overrideButton = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto column = SharedPtr<VerticalStack>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!warning || !overrideText || !check || !buttonRow || !overrideButton || !column || !panel) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    warning.Value()->SetColor(ColorRef::FromTheme(ThemeSlot::Warning));
    auto built = warning.Value()->SetWrapping(ChordConflictWrapWidth, text::TextAlignment::Left);
    check.Value()->SetDesiredSize(ChordIconSize);
    check.Value()->SetVisibility(Visibility::HitTestInvisible);
    if (built) {
        built = check.Value()->SetStyleBrush(
            StyleBrush::Svg(icons::MenuCheck, ChordIconSize, ThemeSlot::Foreground));
    }

    check.Value()->SetColor(ChordOverrideColor);
    // 버튼 안 글자·줄은 누름을 가로채지 않는다(누름은 Override 버튼이 받는다).
    overrideText.Value()->SetVisibility(Visibility::HitTestInvisible);
    buttonRow.Value()->SetVisibility(Visibility::HitTestInvisible);
    // 간격은 자식 사이에만 둔다(칸 네 변 여백이면 간격이 반으로 나뉘고 바깥에도 붙는다).
    const float conflictGap = FindMetric(ChordEditBoxConflictGapMetric);
    StackPanel::SlotArgs buttonSlots[2] = {
        {.align = StackAlignment::Center, .content = check.Value()},
        {.align = StackAlignment::Center, .content = overrideText.Value()}};
    if (built) {
        built = buttonRow.Value()->Construct(
            {.slots = Span<const StackPanel::SlotArgs>(buttonSlots, 2)});
    }

    if (built) {
        built = buttonRow.Value()->SetSpacing(conflictGap);
    }

    if (built) {
        built = overrideButton.Value()->Construct(
            {.content = buttonRow.Value(),
             .onClicked = Delegate<void()>::CreateLambda([this]() noexcept {
                 if (auto confirmed = ConfirmOverride(); !confirmed) {
                     Log::Warning(LogChordEdit, "Overriding the shortcut failed: {Error}",
                                  ErrorCodeName(confirmed.Error()));
                 }
             })});
    }

    StackPanel::SlotArgs columnSlots[2] = {
        {.align = StackAlignment::Start, .content = warning.Value()},
        {.align = StackAlignment::End, .content = overrideButton.Value()}};
    if (built) {
        built =
            column.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(columnSlots, 2)});
    }

    if (built) {
        built = column.Value()->SetSpacing(conflictGap);
    }

    if (built) {
        built = panel.Value()->SetStyleBrush(
            FindStyle<MenuStyle>(MenuStyleName, DefaultMenuStyle()).background);
    }

    if (built) {
        built = panel.Value()->SetPadding(FindMetric(ChordEditBoxConflictPaddingMetric));
    }

    if (built) {
        built = panel.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    override_ = overrideButton.Value();
    return Result<SharedPtr<Element>>::Success(panel.Value());
}

} // namespace rocks::ui
