#include "AssistantComposerBar.h"

#include "AssistantStyle.h"
#include "AssistantText.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Geometry.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float BarHeight = AssistantStyle::SendSize;
constexpr float ToolSize = 28.0f;
constexpr float ToolIcon = 18.0f;
constexpr float AttachGap = 3.0f;
constexpr float ToolGap = 4.0f;
constexpr float IconMargin = 9.0f;
constexpr float ChevronMargin = 7.0f;
constexpr float NameGap = 6.0f;
constexpr float ChevronGap = 4.0f;
constexpr float FoldedWidth =
    IconMargin + ToolIcon + ChevronGap + AssistantStyle::ChevronSize + ChevronMargin;
constexpr float MaxNameWidth = 150.0f;
constexpr float StopRadius = AssistantStyle::SendSize * 0.5f;
// 원의 크기처럼 홀수라 한가운데에 놓인다.
constexpr float SendIcon = 15.0f;
constexpr float StopIcon = 13.0f;
// 단추의 가운데에 놓인 아이콘의 왼쪽 끝이 글의 왼쪽 끝과 맞는 자리다. 아이콘의 그림은 자기 칸보다
// 2만큼 안에서 시작한다.
constexpr float IconArtMargin = 2.0f;
static_assert((ToolSize - ToolIcon) * 0.5f + IconArtMargin == AssistantComposerBar::TextInset);

bool IsOnBar(AgentChatOptionKind kind) noexcept {
    return kind != AgentChatOptionKind::Other;
}

ui::ButtonStyle SendStyle(bool ready) noexcept {
    ui::ButtonStyle style = AssistantStyle::FilledButton(
        ready ? ui::ThemeSlot::Primary : ui::ThemeSlot::Dropdown,
        ready ? ui::ThemeSlot::PrimaryHover : ui::ThemeSlot::Dropdown, StopRadius);
    style.disabled = style.normal;
    if (ready) {
        style.normalForeground = AssistantStyle::Slot(ui::ThemeSlot::White);
    } else {
        style.disabledForeground = AssistantStyle::Slot(ui::ThemeSlot::Hover2);
    }

    return style;
}

} // namespace

AssistantComposerBar::AssistantComposerBar(Allocator& allocator, AssistantParts& parts,
                                           AssistantComposerActions& actions) noexcept
    : Element(allocator), parts_(parts), actions_(actions), choices_(allocator) {
}

AssistantComposerBar::~AssistantComposerBar() noexcept = default;

Result<void> AssistantComposerBar::Build() noexcept {
    const ui::ColorRef color{ui::ColorSource::Foreground};
    attach_ = parts_.MenuButton(
        parts_.Icon(assistant_icons::Attach, ToolIcon, color),
        AssistantStyle::PlainButton(AssistantStyle::ChipRadius), ui::MenuPlacement::Above,
        /*checksAtEnd*/ false, ui::MenuFill::CreateLambda([this](ui::MenuBuilder& menu) noexcept {
            return actions_.FillAttachMenu(menu);
        }));
    more_ = parts_.MenuButton(
        parts_.Icon(ui::icons::Ellipsis, ToolIcon, color),
        AssistantStyle::PlainButton(AssistantStyle::ChipRadius), ui::MenuPlacement::Above,
        /*checksAtEnd*/ false, ui::MenuFill::CreateRaw(this, &AssistantComposerBar::FillMore));
    stop_ = parts_.ButtonOf(
        parts_.Icon(ui::icons::Stop, StopIcon, color),
        AssistantStyle::FilledButton(ui::ThemeSlot::Dropdown, ui::ThemeSlot::Hover, StopRadius),
        Delegate<void()>::CreateLambda([this]() noexcept { actions_.StopWork(); }));
    send_ =
        parts_.ButtonOf(parts_.Icon(assistant_icons::Send, SendIcon, color), SendStyle(false),
                        Delegate<void()>::CreateLambda([this]() noexcept { actions_.Submit(); }));
    const Text attach = Loc("EditorAgent.Composer.Attach", "Attach");
    const Text more = Loc("EditorAgent.Composer.More", "More options");
    const Text stop = Loc("EditorAgent.Composer.Stop", "Stop (Esc)");
    const Text send = Loc("EditorAgent.Composer.Send", "Send");
    parts_.Name(attach_, attach);
    parts_.ToolTip(attach_, attach);
    parts_.Name(more_, more);
    parts_.ToolTip(more_, more);
    parts_.Name(stop_, stop);
    parts_.ToolTip(stop_, stop);
    parts_.Name(send_, send);
    parts_.ToolTip(send_, send);
    if (parts_.IsGood()) {
        parts_.Check(TryAddChild(attach_));
        parts_.Check(TryAddChild(more_));
        parts_.Check(TryAddChild(stop_));
        parts_.Check(TryAddChild(send_));
        more_->SetVisibility(ui::Visibility::Hidden);
        stop_->SetVisibility(ui::Visibility::Collapsed);
        send_->SetEnabled(false);
    }

    return parts_.Take();
}

bool AssistantComposerBar::IsSameList(const AgentChat* chat) const noexcept {
    usize count = 0;
    bool others = false;
    if (chat != nullptr) {
        for (const AgentChatOption& option : chat->Options()) {
            if (!IsOnBar(option.kind)) {
                others = true;
                continue;
            }

            if (count == choices_.Size() || choices_[count].id.View() != option.id.View()) {
                return false;
            }

            ++count;
        }
    }

    return count == choices_.Size() && others == hasOthers_;
}

Result<void> AssistantComposerBar::MakeChoice(const AgentChatOption& option) noexcept {
    Choice choice(parts_.GetAllocator());
    parts_.Check(choice.id.TryAssign(option.id.View()));
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    // 간격은 이름의 상자 안에 둔다. 숨긴 이름도 원하는 폭이 남으므로, 단추를 좁히면 간격까지 함께
    // 0으로 줄어 꺾쇠가 아이콘 바로 뒤로 온다. Auto 칸은 줄지 않는다.
    const ui::StackSlot name{.rule = ui::StackSizeRule::FillContent,
                             .alignment = ui::StackAlignment::Center};
    ui::StackSlot chevron = middle;
    chevron.before = ChevronGap;
    auto row = parts_.Row();
    choice.name =
        parts_.Label(Text(), AssistantStyle::Body(), ui::ColorRef{ui::ColorSource::Foreground});
    parts_.Add(row,
               parts_.Icon(AssistantText::OptionIcon(option.kind), ToolIcon,
                           ui::ColorRef{ui::ColorSource::Foreground}),
               middle);
    choice.nameBox = parts_.Pad({NameGap, 0, 0, 0}, choice.name);
    parts_.Add(row, choice.nameBox, name);
    parts_.Add(row,
               parts_.Icon(ui::icons::ChevronDown, AssistantStyle::ChevronSize,
                           ui::ColorRef{ui::ColorSource::Foreground}),
               chevron);
    const usize index = choices_.Size();
    choice.button = parts_.MenuButton(
        row, AssistantStyle::PlainButton(AssistantStyle::ChipRadius), ui::MenuPlacement::Above,
        /*checksAtEnd*/ false,
        ui::MenuFill::CreateLambda([this, index](ui::MenuBuilder& menu) noexcept {
            return FillOption(*this, choices_[index].id.View(), true, menu);
        }));
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    parts_.Check(choice.button->SetContentPadding({IconMargin, 0, ChevronMargin, 0}));
    // Tab이 왼쪽에서 오른쪽으로 가도록 ⋯ 앞에 넣는다.
    parts_.Check(TryInsertChild(index + 1, choice.button));
    parts_.Check(choices_.TryPushBack(Move(choice)));
    return parts_.Take();
}

Result<void> AssistantComposerBar::Rebuild(const AgentChat& chat) noexcept {
    for (const AgentChatOption& option : chat.Options()) {
        if (!IsOnBar(option.kind)) {
            hasOthers_ = true;
        } else if (auto made = MakeChoice(option); !made) {
            return made;
        }
    }

    return Result<void>::Success();
}

Result<void> AssistantComposerBar::Refresh(const AgentChat* chat, bool maySend) noexcept {
    chat_ = chat;
    if (!IsSameList(chat)) {
        for (const Choice& choice : choices_) {
            RemoveChild(*choice.button);
        }

        choices_.Clear();
        hasOthers_ = false;
        if (chat != nullptr) {
            if (auto made = Rebuild(*chat); !made) {
                return made;
            }
        }

        InvalidateLayout();
    }

    for (Choice& choice : choices_) {
        const AgentChatOption* const option = chat->Option(choice.id.View());
        const AgentChatChoice* const current = option != nullptr ? option->Current() : nullptr;
        const StringView value = option != nullptr ? option->current.View() : StringView();
        if (value != choice.shown.View() || choice.shown.IsEmpty()) {
            parts_.Check(choice.shown.TryAssign(value));
            const Text shown = current != nullptr ? AssistantText::ChoiceName(*option, *current)
                                                  : Text::FromValue(value);
            parts_.SetText(choice.name, shown, AssistantStyle::Body());
            const Text name = option != nullptr ? AssistantText::OptionName(*option) : Text();
            parts_.Check(choice.button->SetAccessibility(name, shown,
                                                         ui::AccessibleBehavior::Custom,
                                                         ui::AccessibleBehavior::Custom, false));
            parts_.ToolTip(choice.button,
                           option != nullptr ? AssistantText::OptionNote(*option) : Text());
            // 에디터의 확인을 모두 끄는 모드는 눈에 띄어야 한다.
            const bool unsafe = option != nullptr && option->kind == AgentChatOptionKind::Mode &&
                                value == AgentChatMode::Bypass;
            choice.name->SetColor(unsafe ? AssistantStyle::Slot(ui::ThemeSlot::Warning)
                                         : ui::ColorRef{ui::ColorSource::Foreground});
            InvalidateLayout();
        }

        // 에이전트가 받아들이기를 기다리는 동안이다.
        choice.button->SetEnabled(!chat->IsChoosing(choice.id.View()));
    }

    const bool works = chat != nullptr && chat->IsWorking();
    if (works != works_) {
        works_ = works;
        Show(stop_, works);
        InvalidateLayout();
    }

    if (maySend != maySend_ || !drawn_) {
        maySend_ = maySend;
        drawn_ = true;
        send_->SetEnabled(maySend);
        parts_.Check(send_->SetStyle(SendStyle(maySend)));
    }

    return parts_.Take();
}

Result<void> AssistantComposerBar::FillOption(AssistantComposerBar& bar, StringView id,
                                              bool heading, ui::MenuBuilder& menu) noexcept {
    const AgentChatOption* const option = bar.chat_ != nullptr ? bar.chat_->Option(id) : nullptr;
    if (option == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (heading) {
        menu.BeginSection(AssistantText::OptionName(*option));
    }

    for (usize index = 0; index < option->choices.Size(); ++index) {
        const AgentChatChoice& choice = option->choices[index];
        // 메뉴가 열린 동안 에이전트가 목록을 바꿀 수 있어 값을 복사해 둔다.
        auto picked =
            SharedPtr<AgentChatPick>::TryMake(bar.parts_.GetAllocator(), bar.parts_.GetAllocator());
        if (!picked) {
            return Result<void>::Failure(picked.Error());
        }

        if (!picked.Value()->option.TryAssign(id) ||
            !picked.Value()->value.TryAssign(choice.value.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const bool current = choice.value.View() == option->current.View();
        menu.AddEntry(
            AssistantText::ChoiceName(*option, choice),
            {.execute = Delegate<void()>::CreateLambda(
                 [&actions = bar.actions_, pick = Move(picked.Value())]() noexcept {
                     actions.ChooseOption(pick->option.View(), pick->value.View());
                 }),
             .isChecked = Delegate<bool()>::CreateLambda([current]() noexcept { return current; }),
             .check = ui::MenuCheckKind::Check,
             .description = AssistantText::ChoiceNote(*option, choice)});
    }

    return Result<void>::Success();
}

Result<void> AssistantComposerBar::FillMore(ui::MenuBuilder& menu) noexcept {
    if (chat_ == nullptr) {
        return Result<void>::Success();
    }

    for (const AgentChatOption& option : chat_->Options()) {
        bool onBar = false;
        for (const Choice& choice : choices_) {
            onBar = onBar || (choice.id.View() == option.id.View() && !choice.folded);
        }

        if (onBar) {
            continue;
        }

        auto id = SharedPtr<AgentChatPick>::TryMake(parts_.GetAllocator(), parts_.GetAllocator());
        if (!id || !id.Value()->option.TryAssign(option.id.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        menu.AddSubMenu(AssistantText::OptionName(option),
                        ui::MenuFill::CreateLambda(
                            [this, pick = Move(id.Value())](ui::MenuBuilder& items) noexcept {
                                return FillOption(*this, pick->option.View(), false, items);
                            }),
                        {.icon = AssistantText::OptionIcon(option.kind),
                         .toolTip = AssistantText::OptionNote(option)});
    }

    return Result<void>::Success();
}

float AssistantComposerBar::FullWidth(const Choice& choice) noexcept {
    const float name = math::Ceil(choice.name->MeasureText(0).x) + 1;
    return FoldedWidth + NameGap + math::Min(name, MaxNameWidth);
}

void AssistantComposerBar::Show(const SharedPtr<ui::Element>& element, bool shows) noexcept {
    const ui::Visibility wanted = shows ? ui::Visibility::Visible : ui::Visibility::Collapsed;
    if (element->GetVisibility() != wanted) {
        element->SetVisibility(wanted);
    }
}

void AssistantComposerBar::ShowInLayout(const SharedPtr<ui::Element>& element, bool shows,
                                        ui::Visibility shown) noexcept {
    const ui::Visibility wanted = shows ? shown : ui::Visibility::Hidden;
    if (element->GetVisibility() != wanted) {
        element->SetVisibility(wanted);
    }
}

Vec2 AssistantComposerBar::ComputeDesiredSize(float) const noexcept {
    return {0, BarHeight};
}

Vec2 AssistantComposerBar::MeasureForWidth(float width) noexcept {
    return {width, BarHeight};
}

Result<void> AssistantComposerBar::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!send_) {
        return Result<void>::Success();
    }

    const float width = geometry.size.x;
    const float ends = AssistantStyle::SendSize + (works_ ? AssistantStyle::SendSize + ToolGap : 0);
    const float room = width - ends - ToolSize - AttachGap - ToolGap;
    float full = hasOthers_ ? ToolSize + ToolGap : 0;
    for (const Choice& choice : choices_) {
        full += FullWidth(choice) + ToolGap;
    }

    // 이름은 모두 보이거나 모두 뺀다. 하나만 남으면 그것이 켜진 것처럼 보인다.
    const bool named = full <= room;
    const usize count = choices_.Size();
    usize shown = count;
    if (!named) {
        const float step = FoldedWidth + ToolGap;
        const auto fits = [&](usize kept) noexcept {
            const bool needsMore = hasOthers_ || kept < count;
            return static_cast<float>(kept) * step + (needsMore ? ToolSize + ToolGap : 0) <= room;
        };
        while (shown > 0 && !fits(shown)) {
            --shown;
        }
    }

    for (usize index = 0; index < count; ++index) {
        Choice& choice = choices_[index];
        choice.folded = index >= shown;
        ShowInLayout(choice.button, !choice.folded);
        ShowInLayout(choice.nameBox, named, ui::Visibility::HitTestInvisible);
    }

    const bool needsMore = hasOthers_ || shown < count;
    ShowInLayout(more_, needsMore);

    Result<void> placed = Result<void>::Success();
    const auto place = [&](const SharedPtr<ui::Element>& child, float left, Vec2 size) noexcept {
        if (placed) {
            placed = child->ArrangeIfNeeded(geometry.MakeChild(
                size, {1, 0, 0, 1, left, math::Floor((geometry.size.y - size.y) * 0.5f)}, {}, {}));
        }
    };
    place(attach_, 0, {ToolSize, ToolSize});
    float left = ToolSize + AttachGap;
    for (usize index = 0; index < shown; ++index) {
        const float size = named ? FullWidth(choices_[index]) : FoldedWidth;
        place(choices_[index].button, left, {size, ToolSize});
        left += size + ToolGap;
    }

    if (needsMore) {
        place(more_, left, {ToolSize, ToolSize});
    }

    constexpr Vec2 Round{AssistantStyle::SendSize, AssistantStyle::SendSize};
    place(send_, width - Round.x, Round);
    if (works_) {
        place(stop_, width - Round.x * 2 - ToolGap, Round);
    }

    return placed;
}

} // namespace rocks::editor
