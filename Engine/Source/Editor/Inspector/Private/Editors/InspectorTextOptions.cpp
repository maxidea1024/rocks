#include "InspectorTextOptions.h"

#include "../InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/CodeTextRegistry.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextLabel.h>

// Text 값 칸 고급 메뉴 단추다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — UE
// STextPropertyEditableTextBox 고급 메뉴의 Localize·String Table·Inline Text 묶음).
namespace rocks::editor {

namespace {

// UE 문구다(STextPropertyEditableTextBox.cpp — "AdvancedTextSettingsComboToolTip"·
// "TextNotLocalizedWarningToolTip"·"TextLocalizableLabel"·"TextLocalizableCheckBoxToolTip". Rocks는
// String Table 대신 코드 문구 — 6.4절).
constexpr TextLiteral TextOptionsToolTip =
    Loc("Inspector.Text.OptionsToolTip", "Edit advanced text settings.");
constexpr TextLiteral TextNotLocalizedToolTip =
    Loc("Inspector.Text.NotLocalizedToolTip",
        "This text is not localized and won't be translated.\nYou can change this by editing "
        "the advanced text settings.");
constexpr TextLiteral TextLocalizeLabel = Loc("Inspector.Text.Localize", "Localize");
constexpr TextLiteral TextLocalizeToolTip =
    Loc("Inspector.Text.LocalizeToolTip",
        "Whether to give this text an id so it can be translated.\nIf off, the text is not "
        "localized and shows its source in every language.");
constexpr TextLiteral TextCodeHeading = Loc("Inspector.Text.CodeText", "Code Text");
constexpr TextLiteral TextNoCodeTexts =
    Loc("Inspector.Text.NoCodeTexts", "No code texts available");
constexpr TextLiteral TextUnlinkLabel = Loc("Inspector.Text.Unlink", "Unlink");
constexpr TextLiteral TextUnlinkToolTip =
    Loc("Inspector.Text.UnlinkToolTip",
        "Turns the code text into an asset text with the same source, so the source can be edited");
constexpr TextLiteral TextInlineHeading = Loc("Inspector.Text.InlineText", "Inline Text");
// 코드 문구를 쓰지 않는 값의 콤보 글이다.
constexpr TextLiteral TextNoCodeSelected = Loc("Inspector.Text.NoCodeSelected", "None");
constexpr TextLiteral TextSourceLabel = Loc("Inspector.Text.Source", "Source");
constexpr TextLiteral TextShownLabel = Loc("Inspector.Text.Shown", "Shown");

// 아이콘 크기다(값 칸 작은 단추와 같다).
constexpr Vec2 TextOptionsIconSize = InspectorValueIconSize;

} // namespace

InspectorTextOptions::InspectorTextOptions(Allocator& allocator, SharedPtr<InspectorTextMenu> menu,
                                           SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                                           float fontSize) noexcept
    : MenuAnchor(allocator), allocator_(allocator), menu_(Move(menu)), shaper_(Move(shaper)),
      platform_(platform), fontSize_(fontSize) {
}

InspectorTextOptions::~InspectorTextOptions() noexcept {
    // 열린 메뉴가 이 단추보다 오래 남지 않게 끊는다.
    DisconnectMenu();
}

Result<void> InspectorTextOptions::Initialize() noexcept {
    if (!menu_ || !shaper_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    icon_ = icon.Value();
    icon_->SetDesiredSize(TextOptionsIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    auto built =
        Construct({.content = icon_,
                   .makeMenu = MenuFactory::CreateRaw(this, &InspectorTextOptions::MakeMenu)});
    if (built) {
        // 아이콘을 가운데에 둔다(기본 Fill이면 행 높이로 늘어나 세로로 길쭉해진다 — 값 칸 작은
        // 단추 MakeValueIconButton과 같은 정렬).
        SetContentAlignment(ui::StackAlignment::Center, ui::StackAlignment::Center);
        built = SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle);
    }

    if (built) {
        built = Refresh();
    }

    return built;
}

Result<void> InspectorTextOptions::Refresh() noexcept {
    if (!icon_ || !menu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool warning = !menu_->IsLocalizable();
    if (iconSet_ && warning == warning_) {
        return Result<void>::Success();
    }

    // 번역 대상이 아니면 경고 아이콘·툴팁이다(UE GetAdvancedTextSettingsComboImage).
    const ui::VectorImageKey key = warning ? ui::icons::Warning : ui::icons::Settings;
    auto set = icon_->SetStyleBrush(
        ui::StyleBrush::Svg(key, TextOptionsIconSize, ui::ThemeSlot::Foreground));
    if (set) {
        set = ui::SetTextToolTip(*this, allocator_, shaper_,
                                 Text(warning ? TextNotLocalizedToolTip : TextOptionsToolTip));
    }

    if (!set) {
        return set;
    }

    warning_ = warning;
    iconSet_ = true;
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> InspectorTextOptions::MakeMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *this);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 메뉴는 지금 값으로 짓는다(초점이 남은 칸은 다시 보이기를 받지 못했을 수 있다).
    const SharedPtr<InspectorTextMenu> state = menu_;
    if (auto read = state->Reload(); !read) {
        return Result<SharedPtr<ui::Element>>::Failure(read.Error());
    }

    ui::MenuBuilder menu(context.Value(), this);
    menu.AddEntry(TextLocalizeLabel,
                  {.execute = Delegate<void()>::CreateLambda([state]() noexcept {
                       // 미정(섞임)에서 누르면 켠다(UE SCheckBox Undetermined → Checked).
                       const bool on = state->LocalizeState() != InspectorLocalizeState::On;
                       if (auto set = state->SetLocalizable(on); !set) {
                           WarnHandleError(state->Handle(), "localize", set.Error());
                       }
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [state]() noexcept { return state->CanChangeForm(); }),
                   .isChecked = Delegate<bool()>::CreateLambda([state]() noexcept {
                       return state->LocalizeState() == InspectorLocalizeState::On;
                   }),
                   .check = ui::MenuCheckKind::Check,
                   .toolTip = Text(TextLocalizeToolTip)});

    // 메뉴 안 글자 줄은 메뉴 항목 글꼴이다(항목 이름과 같은 크기).
    const ui::FontStyle lineFont = context.Value()->Style().label.font;
    menu.BeginSection(TextCodeHeading);
    Array<CodeTextEntry> entries(allocator_);
    Array<StringView> keys(allocator_);
    auto copied = CopyCodeTextRegistry(entries);
    if (copied) {
        copied = keys.TryReserve(entries.Size());
    }

    if (!copied) {
        return Result<SharedPtr<ui::Element>>::Failure(copied.Error());
    }

    int32 selected = -1;
    for (const CodeTextEntry& entry : entries) {
        if (entry.key.View() == state->CodeKey()) {
            selected = static_cast<int32>(keys.Size());
        }

        // 용량을 위에서 잡았으므로 실패하지 않는다.
        (void)keys.TryPushBack(entry.key.View());
    }

    if (keys.IsEmpty()) {
        auto none = context.Value()->MakeLabel(Text(TextNoCodeTexts), lineFont);
        if (!none) {
            return Result<SharedPtr<ui::Element>>::Failure(none.Error());
        }

        menu.AddWidget(Text(), none.Value());
    } else {
        auto combo =
            SharedPtr<ui::SearchableComboBox>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!combo) {
            return Result<SharedPtr<ui::Element>>::Failure(combo.Error());
        }

        // 고르면 모든 대상을 그 코드 문구로 바꾸고 메뉴를 닫는다(콤보·문맥은 약하게 쥔다). UE
        // SComboBox OnSelectionChanged_Internal과 같이 탐색(Navigation)만 넘긴다 — 열린 목록의
        // 누름·Enter(Direct)·검색 Enter(Key)와 닫힌 콤보의 화살표(Key — UE SetSelectedItem도
        // 확정한다)는 고름이다. 해제(-1)는 이 메뉴에서 일어나지 않는다.
        const WeakPtr<ui::SearchableComboBox> weakCombo(combo.Value());
        const WeakPtr<ui::MenuContext> weakMenu(context.Value());
        auto made = combo.Value()->Construct(
            {.options = keys.View(),
             .selected = selected,
             .fontSize = fontSize_,
             .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
                 [state, weakCombo, weakMenu](int32 index, ui::SelectionCause cause) noexcept {
                     const SharedPtr<ui::SearchableComboBox> shown = weakCombo.Lock();
                     if (!shown || index < 0 || cause == ui::SelectionCause::Navigation) {
                         return;
                     }

                     const StringView key = shown->OptionAt(static_cast<usize>(index));
                     if (auto set = state->PickCode(key); !set) {
                         WarnHandleError(state->Handle(), "pick a code text for", set.Error());
                     }

                     if (const SharedPtr<ui::MenuContext> open = weakMenu.Lock()) {
                         open->CloseAll();
                     }
                 }),
             .emptyText = Text(TextNoCodeSelected)});
        if (!made) {
            return Result<SharedPtr<ui::Element>>::Failure(made.Error());
        }

        combo.Value()->SetEnabled(state->CanChangeForm());
        menu.AddWidget(Text(), combo.Value());
    }

    menu.AddEntry(TextUnlinkLabel, {.execute = Delegate<void()>::CreateLambda([state]() noexcept {
                                        if (auto set = state->Unlink(); !set) {
                                            WarnHandleError(state->Handle(), "unlink", set.Error());
                                        }
                                    }),
                                    .canExecute = Delegate<bool()>::CreateLambda(
                                        [state]() noexcept { return state->CanUnlink(); }),
                                    .toolTip = Text(TextUnlinkToolTip)});

    // 읽기 전용 줄이다(보이는 창 언어로 풀린다 — 표시 줄은 값 Text 자체).
    menu.BeginSection(TextInlineHeading);
    auto identity = state->IdentityText();
    if (!identity) {
        return Result<SharedPtr<ui::Element>>::Failure(identity.Error());
    }

    if (identity.Value().IsValid()) {
        auto line = context.Value()->MakeLabel(identity.Value(), lineFont);
        if (!line) {
            return Result<SharedPtr<ui::Element>>::Failure(line.Error());
        }

        menu.AddWidget(Text(), line.Value());
    }

    struct TextLine {
        const TextLiteral* label;
        Text value;
    };

    const TextLine lines[] = {{&TextSourceLabel, state->SourceText()},
                              {&TextShownLabel, state->ShownText()}};
    for (const TextLine& shownLine : lines) {
        if (!shownLine.value.IsValid()) {
            continue;
        }

        auto line = context.Value()->MakeLabel(shownLine.value, lineFont);
        if (!line) {
            return Result<SharedPtr<ui::Element>>::Failure(line.Error());
        }

        menu.AddWidget(Text(*shownLine.label), line.Value());
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

} // namespace rocks::editor
