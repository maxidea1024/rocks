#include <Core/Diagnostics/Log.h>
#include <ToolElements/Controls\ChordEditBox.h>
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
// 칸 바탕(입력 상자 모양 — UE SChordEditBox는 SEditableTextBox 안에 그린다)이다.
constexpr float ChordBoxCornerRadius = 4.0f;
constexpr float ChordBoxOutline = 1.0f;
constexpr Vec4 ChordBoxPadding{4.0f, 2.0f, 2.0f, 2.0f};
constexpr Vec2 ChordIconSize{16.0f, 16.0f};
// 충돌 팝업 안쪽 여백·줄 간격이다.
constexpr Vec4 ChordConflictPadding{8.0f, 6.0f, 8.0f, 6.0f};
constexpr float ChordConflictGap = 4.0f;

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
    auto label = MakePlainLabel(allocator_, *shaper_, {}, fontSize);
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
        built = clear.Value()->SetSlotPlacement({.padding = ChordClearPadding});
    }

    StackPanel::SlotArgs slots[2] = {
        {.size = Fill(1.0f), .align = StackAlignment::Center, .content = label.Value()},
        {.align = StackAlignment::Center, .content = clear.Value()}};
    if (built) {
        built = row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, 2)});
    }

    if (built) {
        built = box.Value()->SetStyleBrush(StyleBrush::RoundedBox(
            ThemeSlot::Input, ChordBoxCornerRadius, ThemeSlot::InputOutline, ChordBoxOutline));
    }

    if (built) {
        built = box.Value()->SetPadding(ChordBoxPadding);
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
    (void)SetStyle(ButtonStyle{});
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

void ChordEditBox::ShowText(StringView text, bool hint) noexcept {
    if (!label_) {
        return;
    }

    (void)text_.TryAssign(text);
    if (auto shaped = ShapePlainLabel(allocator_, *shaper_, *label_, text,
                                      hint ? ChordHintFontSize : fontSize_);
        !shaped) {
        Log::Warning(LogChordEdit, "The shortcut text could not be shaped: {Error}",
                     ErrorCodeName(shaped.Error()));
    }

    label_->SetColor(LinearColor{1.0f, 1.0f, 1.0f, hint ? ChordHintOpacity : 1.0f});
}

void ChordEditBox::Refresh() noexcept {
    if (!label_) {
        return;
    }

    String text(allocator_);
    bool hint = false;
    if (editing_) {
        // 편집 중: 누르는 보조 키, 없으면 힌트(기본값이 있으면 "Default: …").
        (void)AppendHeld(held_, text);
        if (text.IsEmpty()) {
            hint = true;
            const CommandInfo* info = Command();
            const KeyChord fallback = !info                         ? KeyChord{}
                                      : slot_ == CommandPrimarySlot ? info->defaults.primary
                                                                    : info->defaults.secondary;
            if (fallback == KeyChord{}) {
                (void)text.TryAssign(ChordTypeHint);
            } else {
                (void)text.TryAssign("Default: ");
                (void)FormatKeyChord(fallback, text);
            }
        }
    } else {
        (void)FormatKeyChord(CurrentChord(), text);
    }

    ShowText(text.View(), hint);
    if (clear_) {
        // 편집 중이 아니고 바인딩이 있을 때만 보인다(없으면 자리 유지 — UE 179–191행).
        clear_->SetVisibility(!editing_ && CurrentChord() != KeyChord{} ? Visibility::Visible
                                                                        : Visibility::Hidden);
    }
}

StringView ChordEditBox::DefaultAccessibleText() const noexcept {
    return text_.IsEmpty() ? ChordUnboundText : text_.View();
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
    if (editing_) {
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
    if (match && !(match->command == command_ && match->slot == slot_)) {
        // 충돌: 확정하지 않고 팝업을 연다(UE SChordEditor 210–264행).
        pending_ = chord;
        clash_ = match;
        if (auto opened = Open(); !opened) {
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

    // 다른 명령에서 같은 chord가 든 칸만 비운다(그 명령의 다른 칸은 그대로 — UE 250–258행).
    const CommandInfo* other = clash_->set ? clash_->set->Find(clash_->command) : nullptr;
    auto cleared = other ? bindings_->SetChord(*other, clash_->slot, {})
                         : Result<void>::Failure(ErrorCode::NotFound);
    auto assigned = cleared ? Assign(pending_.Value()) : Result<void>::Failure(cleared.Error());
    pending_.Reset();
    clash_.Reset();
    editing_ = false;
    Close();
    Refresh();
    return assigned;
}

Result<SharedPtr<Element>> ChordEditBox::MakeConflictPanel() noexcept {
    if (!pending_ || !clash_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    const CommandInfo* other = clash_->set ? clash_->set->Find(clash_->command) : nullptr;
    String message(allocator_);
    auto written = FormatKeyChord(pending_.Value(), message);
    if (written) {
        written = message.TryAppend(" is already bound to ");
    }

    if (written) {
        written = message.TryAppend(other ? other->label.View() : StringView{});
    }

    auto warning = written ? MakePlainLabel(allocator_, *shaper_, message.View(), fontSize_)
                           : Result<SharedPtr<TextLabel>>::Failure(written.Error());
    auto overrideText = MakePlainLabel(allocator_, *shaper_, ChordOverrideLabel, fontSize_);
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
    StackPanel::SlotArgs buttonSlots[2] = {
        {.align = StackAlignment::Center, .content = check.Value()},
        {.padding = ChordConflictGap * 0.5f,
         .align = StackAlignment::Center,
         .content = overrideText.Value()}};
    if (built) {
        built = buttonRow.Value()->Construct(
            {.slots = Span<const StackPanel::SlotArgs>(buttonSlots, 2)});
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
        {.padding = ChordConflictGap * 0.5f,
         .align = StackAlignment::End,
         .content = overrideButton.Value()}};
    if (built) {
        built =
            column.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(columnSlots, 2)});
    }

    if (built) {
        built = panel.Value()->SetStyleBrush(DefaultMenuStyle().background);
    }

    if (built) {
        built = panel.Value()->SetPadding(ChordConflictPadding);
    }

    if (built) {
        built = panel.Value()->TryAddChild(column.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

} // namespace rocks::ui
