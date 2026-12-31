#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionSectionsPanel.h"

#include "../../EditorAnimationLog.h"
#include "../AnimationCompositionEdits.h"
#include "../AnimationCompositionIssueTexts.h"
#include "../AnimationCompositionSectionCommands.h"
#include "AnimationCompositionPreview.h"

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <UiCore/ColorRef.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Styles/ComboBoxStyle.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace animation_composition_sections_panel {

constexpr TextLiteral CreateDefaultText =
    Loc("AnimationCompositionEditor.Sections.CreateDefault", "Create Default",
        {.note = "Button. It links the sections of a composition in the order they are placed."});
constexpr TextLiteral CreateDefaultToolTip =
    Loc("AnimationCompositionEditor.Sections.CreateDefaultToolTip",
        "Links the sections in the order they are placed. The last section ends the composition.");
constexpr TextLiteral ClearText =
    Loc("AnimationCompositionEditor.Sections.Clear", "Clear",
        {.note = "Button. It removes all links between the sections of a composition."});
constexpr TextLiteral ClearToolTip = Loc("AnimationCompositionEditor.Sections.ClearToolTip",
                                         "Removes all links between the sections.");
constexpr TextLiteral PreviewAllText =
    Loc("AnimationCompositionEditor.Sections.PreviewAll", "Preview All",
        {.note = "Button. It plays every section in the order they are placed."});
constexpr TextLiteral PreviewAllToolTip =
    Loc("AnimationCompositionEditor.Sections.PreviewAllToolTip",
        "Previews every section in the order they are placed. The links are ignored.");
constexpr TextLiteral PreviewRowToolTip = Loc("AnimationCompositionEditor.Sections.PreviewRow",
                                              "Previews the sections of this row from the start.");
constexpr TextLiteral PreviewSectionToolTip =
    Loc("AnimationCompositionEditor.Sections.PreviewSection",
        "Selects this section and previews it with the sections of this row.");

constexpr TextLiteral EndsToolTip =
    Loc("AnimationCompositionEditor.Sections.Ends",
        "The composition ends after this section. Click to choose the next section.");
constexpr TextLiteral RepeatsToolTip =
    Loc("AnimationCompositionEditor.Sections.Repeats",
        "This section repeats. Click to choose the next section.");
constexpr TextLiteral ContinuesToolTip =
    Loc("AnimationCompositionEditor.Sections.Continues",
        "The next section is {Name}. Click to choose another section.");
constexpr TextLiteral NoneText =
    Loc("AnimationCompositionEditor.Sections.None", "None",
        {.note = "Item in the list of next sections: no section follows."});
constexpr TextLiteral NoNameText = Loc("AnimationCompositionEditor.Sections.NoName", "None",
                                       {.note = "A section that has no name."});

constexpr ui::VectorImageKey LoopIcon = ui::VectorImageKey::FromPath("AnimationPreview/Loop");
constexpr Vec2 IconSize{16.0f, 16.0f};
constexpr Vec2 NextIconSize{12.0f, 12.0f};
// 탭의 가장자리, 단추 사이, 줄 사이의 여백이다.
constexpr float Gap = 4.0f;
// 이보다 긴 섹션 이름은 줄인다.
constexpr float MaximumNameWidth = 200.0f;
constexpr float ProgressHeight = 3.0f;
constexpr float ProgressGap = 2.0f;
// 순환에 든 섹션의 바탕이다. 글자가 읽히게 옅다.
constexpr float LoopedOpacity = 0.35f;
constexpr float LoopedHoverOpacity = 0.5f;

ui::ButtonStyle LoopedBoxStyle() noexcept {
    ui::ButtonStyle style = ui::DefaultButtonStyle();
    for (ui::StyleBrush* const brush : {&style.normal, &style.hovered, &style.pressed}) {
        brush->fill = ui::ColorRef::FromTheme(ui::ThemeSlot::AccentGreen);
        brush->opacity = LoopedOpacity;
    }

    style.hovered.opacity = LoopedHoverOpacity;
    return style;
}

Text NameOf(const AnimationCompositionEdits& edits, Name name) noexcept {
    Text shown = edits.NameText(name);
    return shown.IsEmpty() ? Text(NoNameText) : Move(shown);
}

} // namespace animation_composition_sections_panel

AnimationCompositionSectionsPanel::AnimationCompositionSectionsPanel(Allocator& allocator) noexcept
    : allocator_(allocator), shown_(allocator), chains_(allocator), items_(allocator),
      plays_(allocator) {
}

AnimationCompositionSectionsPanel::~AnimationCompositionSectionsPanel() noexcept {
    Release();
}

Result<void>
AnimationCompositionSectionsPanel::Build(AnimationCompositionSectionsPanelArgs&& args) noexcept {
    using namespace animation_composition_sections_panel;
    if (!args.shaper || args.edits == nullptr || args.commands == nullptr ||
        args.preview == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    auto root = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto rows = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    if (!root || !rows || !scroll) {
        return Result<void>::Failure(!root ? root.Error() : !rows ? rows.Error() : scroll.Error());
    }

    root_ = Move(root.Value());
    rows_ = Move(rows.Value());
    auto done = rows_->SetSpacing(Gap);
    if (done) {
        done = BuildButtons();
    }

    if (done) {
        done = scroll.Value()->Construct({.content = rows_});
    }

    if (!done) {
        return done;
    }

    ui::StackSlot area = ui::Fill(1.0f);
    area.crossBefore = Gap;
    area.crossAfter = Gap;
    return root_->TryAddSlot(SharedPtr<ui::Element>(scroll.Value()), area);
}

Result<SharedPtr<ui::Button>>
AnimationCompositionSectionsPanel::MakeTextButton(TextLiteral text, TextLiteral toolTip,
                                                  Delegate<void()>&& onClicked) const noexcept {
    using Made = Result<SharedPtr<ui::Button>>;
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, Text(text), ui::NormalFontSize);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!label || !button) {
        return Made::Failure(!label ? label.Error() : button.Error());
    }

    auto built =
        button.Value()->Construct({.content = label.Value(), .onClicked = Move(onClicked)});
    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator_, args_.shaper, Text(toolTip));
    }

    // 누른 뒤의 Space가 단추를 다시 누르지 않고 재생을 바꾼다.
    button.Value()->SetFocusable(false);
    return built ? Move(button) : Made::Failure(built.Error());
}

Result<void> AnimationCompositionSectionsPanel::BuildButtons() noexcept {
    using namespace animation_composition_sections_panel;
    auto line = SharedPtr<ui::WrapStack>::TryMake(allocator_, allocator_);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    const SharedPtr<AnimationCompositionSectionsPanel> self = SharedFromThis();
    auto created = MakeTextButton(CreateDefaultText, CreateDefaultToolTip,
                                  Delegate<void()>::CreateWeakLambda(self, [this]() noexcept {
                                      if (args_.commands != nullptr) {
                                          args_.commands->LinkInOrder();
                                      }
                                  }));
    auto cleared = MakeTextButton(ClearText, ClearToolTip,
                                  Delegate<void()>::CreateWeakLambda(self, [this]() noexcept {
                                      if (args_.commands != nullptr) {
                                          args_.commands->ClearLinks();
                                      }
                                  }));
    auto all = MakeTextButton(PreviewAllText, PreviewAllToolTip,
                              Delegate<void()>::CreateWeakLambda(self, [this]() noexcept {
                                  if (args_.preview != nullptr) {
                                      args_.preview->PreviewAll();
                                  }
                              }));
    if (!created || !cleared || !all) {
        return Result<void>::Failure(!created   ? created.Error()
                                     : !cleared ? cleared.Error()
                                                : all.Error());
    }

    createDefault_ = Move(created.Value());
    clear_ = Move(cleared.Value());
    previewAll_ = Move(all.Value());
    line.Value()->SetUseAllottedSize(true);
    auto done = line.Value()->SetSpacing({Gap, Gap});
    for (const SharedPtr<ui::Button>& button : {createDefault_, clear_, previewAll_}) {
        done = done ? line.Value()->TryAddChild(SharedPtr<ui::Element>(button)) : Move(done);
    }

    return done ? root_->TryAddSlot(
                      SharedPtr<ui::Element>(line.Value()),
                      {.before = Gap, .after = Gap, .crossBefore = Gap, .crossAfter = Gap})
                : Move(done);
}

void AnimationCompositionSectionsPanel::Release() noexcept {
    for (const Item& item : items_) {
        if (item.next) {
            item.next->DisconnectMenu();
        }
    }

    // 이 처리기 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    args_.onPicked.Unbind();
    args_.edits = nullptr;
    args_.commands = nullptr;
    args_.preview = nullptr;
    args_.shaper.Reset();
}

SharedPtr<ui::Element> AnimationCompositionSectionsPanel::Element() const noexcept {
    return SharedPtr<ui::Element>(root_);
}

void AnimationCompositionSectionsPanel::Update() noexcept {
    if (args_.edits == nullptr || !createDefault_) {
        return;
    }

    FollowSections();
    const bool canEdit = args_.edits->CanEdit();
    createDefault_->SetEnabled(args_.commands->CanLinkInOrder());
    clear_->SetEnabled(args_.commands->CanClearLinks());
    for (const Item& item : items_) {
        item.next->SetEnabled(canEdit);
    }

    ShowProgress();
}

// ---- 줄 ----

Result<void> AnimationCompositionSectionsPanel::ReadSections(Array<Shown>& out) const noexcept {
    const AnimationCompositionEdits& edits = *args_.edits;
    const Span<const AnimationCompositionSection> sections = edits.Stored().Sections();
    for (uint32 index = 0; index < sections.Size(); ++index) {
        const AnimationCompositionSection& section = sections[index];
        Shown shown{.number = edits.SectionNumber(index),
                    .name = section.name,
                    .nextName = section.nextSection};
        for (uint32 next = 0; next < sections.Size() && !section.nextSection.IsNone(); ++next) {
            if (sections[next].name == section.nextSection) {
                shown.next = next;
                shown.isLater = sections[next].startTime > section.startTime;
                break;
            }
        }

        if (const AnimationCompositionDiagnostic* const issue = edits.FindSectionIssue(index)) {
            shown.issue = issue->issue;
        }

        if (auto added = out.TryPushBack(shown); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

bool AnimationCompositionSectionsPanel::IsMenuOpen() const noexcept {
    for (const Item& item : items_) {
        if (item.next->IsOpen()) {
            return true;
        }
    }

    return false;
}

void AnimationCompositionSectionsPanel::FollowSections() noexcept {
    const uint64 revision = args_.edits->Revision();
    // 끄는 동안의 값은 아직 에셋에 없다.
    if (args_.edits->IsEditing() || (watched_ && *watched_ == revision) || IsMenuOpen()) {
        return;
    }

    // 실패해도 다음에 바뀔 때까지 되풀이하지 않는다.
    watched_ = revision;
    Array<Shown> read(allocator_);
    auto done = ReadSections(read);
    if (done && read == shown_) {
        return;
    }

    ClearRows();
    shown_ = Move(read);
    done = done ? BuildRows() : Move(done);
    if (!done) {
        ClearRows();
        shown_.Clear();
        Log::Warning(LogEditorAnimation,
                     "The sections of the composition could not be shown ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

void AnimationCompositionSectionsPanel::ClearRows() noexcept {
    played_.Reset();
    items_.Clear();
    plays_.Clear();
    while (rows_->ChildCount() > 0) {
        (void)rows_->RemoveChild(*rows_->ChildAt(rows_->ChildCount() - 1));
    }
}

Result<void> AnimationCompositionSectionsPanel::BuildRows() noexcept {
    Array<AnimationCompositionTimelineSection> sections(allocator_);
    for (const Shown& shown : shown_) {
        AnimationCompositionTimelineSection section;
        section.next = shown.next;
        if (auto added = sections.TryPushBack(section); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    auto done = chains_.Build(sections.View());
    for (uint32 row = 0; done && row < chains_.Count(); ++row) {
        done = AddRow(row);
    }

    return done;
}

Result<void> AnimationCompositionSectionsPanel::AddRow(uint32 row) noexcept {
    using namespace animation_composition_sections_panel;
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto wrap = SharedPtr<ui::WrapStack>::TryMake(allocator_, allocator_);
    if (!line || !wrap) {
        return Result<void>::Failure(!line ? line.Error() : wrap.Error());
    }

    const Span<const uint32> sections = chains_.Sections(row);
    auto play = MakePlayButton(shown_[sections[0]].number);
    if (!play) {
        return Result<void>::Failure(play.Error());
    }

    wrap.Value()->SetUseAllottedSize(true);
    auto done = wrap.Value()->SetSpacing({Gap, Gap});
    for (usize index = 0; done && index < sections.Size(); ++index) {
        // 섹션과 그 다음 단추는 줄이 접혀도 떨어지지 않는다.
        auto pair = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
        Item item;
        item.row = row;
        item.section = sections[index];
        auto box = MakeSectionBox(item);
        auto next = MakeNextButton(item);
        if (!pair || !box || !next) {
            return Result<void>::Failure(!pair ? pair.Error() : !box ? box.Error() : next.Error());
        }

        done = pair.Value()->TryAddSlot(box.Value(), ui::Auto);
        if (done) {
            done = pair.Value()->TryAddSlot(
                next.Value(), {.before = Gap, .alignment = ui::StackAlignment::Start});
        }

        if (done) {
            done = wrap.Value()->TryAddChild(SharedPtr<ui::Element>(pair.Value()));
        }

        if (done) {
            auto kept = items_.TryPushBack(Move(item));
            done = kept ? Move(done) : Result<void>::Failure(kept.Error());
        }
    }

    if (const uint32 back = chains_.LoopsTo(row); done && back != AnimationCompositionNoSection) {
        auto label = ui::MakePlainLabel(
            allocator_, args_.shaper, NameOf(*args_.edits, shown_[back].name), ui::NormalFontSize);
        done = label ? wrap.Value()->TryAddChild(SharedPtr<ui::Element>(label.Value()))
                     : Result<void>::Failure(label.Error());
    }

    if (done) {
        done = line.Value()->TryAddSlot(play.Value(),
                                        {.after = Gap, .alignment = ui::StackAlignment::Start});
    }

    if (done) {
        done = line.Value()->TryAddSlot(SharedPtr<ui::Element>(wrap.Value()), ui::Fill(1.0f));
    }

    return done ? rows_->TryAddChild(SharedPtr<ui::Element>(line.Value())) : Move(done);
}

Result<SharedPtr<ui::Element>>
AnimationCompositionSectionsPanel::MakePlayButton(uint32 head) noexcept {
    using namespace animation_composition_sections_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Made::Failure(!icon ? icon.Error() : button.Error());
    }

    icon.Value()->SetDesiredSize(IconSize);
    auto done =
        icon.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(ui::icons::Play, IconSize));
    if (done) {
        done = button.Value()->Construct(
            {.content = icon.Value(),
             .style = ui::SimpleButtonStyle(),
             .onClicked =
                 Delegate<void()>::CreateWeakLambda(SharedFromThis(), [this, head]() noexcept {
                     if (args_.preview != nullptr) {
                         args_.preview->GoToSection(head, Optional<uint32>(head));
                     }
                 })});
    }

    if (done) {
        done =
            ui::SetTextToolTip(*button.Value(), allocator_, args_.shaper, Text(PreviewRowToolTip));
    }

    if (done) {
        auto kept = plays_.TryPushBack(button.Value());
        done = kept ? Move(done) : Result<void>::Failure(kept.Error());
    }

    button.Value()->SetFocusable(false);
    return done ? Made::Success(SharedPtr<ui::Element>(button.Value()))
                : Made::Failure(done.Error());
}

Result<SharedPtr<ui::Element>>
AnimationCompositionSectionsPanel::MakeSectionBox(Item& item) noexcept {
    using namespace animation_composition_sections_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    const Shown& shown = shown_[item.section];
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    auto limit = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto progress = SharedPtr<ui::ProgressBar>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, args_.shaper, NameOf(*args_.edits, shown.name),
                                    ui::NormalFontSize);
    if (!stack || !button || !limit || !progress || !label) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto done = ui::EnableEllipsis(*label.Value(), allocator_, args_.shaper, ui::NormalFontSize);
    if (done) {
        done = limit.Value()->SetSizeRange({}, {MaximumNameWidth, NumericLimits<float>::Max()});
    }

    if (done) {
        done = limit.Value()->TryAddChild(SharedPtr<ui::Element>(label.Value()));
    }

    const uint32 number = shown.number;
    const uint32 head = shown_[chains_.Sections(item.row)[0]].number;
    ui::Button::Args args{
        .content = limit.Value(),
        .onClicked = Delegate<void()>::CreateWeakLambda(
            SharedFromThis(), [this, number, head]() noexcept { Pick(number, head); })};
    if (chains_.IsLooped(item.row, item.section)) {
        args.style = LoopedBoxStyle();
    }

    // 다음 섹션의 문제는 다음 단추에 보인다.
    const bool hasIssue = shown.issue && *shown.issue != AnimationCompositionIssue::NextSection;
    if (hasIssue) {
        label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Error));
    }

    if (done) {
        done = button.Value()->Construct(Move(args));
    }

    if (done) {
        AnimationCompositionDiagnostic issue;
        issue.issue = hasIssue ? *shown.issue : AnimationCompositionIssue::None;
        done = ui::SetTextToolTip(*button.Value(), allocator_, args_.shaper,
                                  hasIssue ? AnimationCompositionIssueText(issue)
                                           : Text(PreviewSectionToolTip));
    }

    if (done) {
        done = progress.Value()->Construct(
            ui::ProgressBar::Args{.desiredSize = Vec2(0.0f, ProgressHeight)});
    }

    if (done) {
        done = stack.Value()->TryAddSlot(SharedPtr<ui::Element>(button.Value()), ui::Auto);
    }

    if (done) {
        // 숨어 있는 동안에도 자리를 차지해 막대가 옮겨 갈 때 줄이 흔들리지 않는다.
        progress.Value()->SetVisibility(ui::Visibility::Hidden);
        done = stack.Value()->TryAddSlot(SharedPtr<ui::Element>(progress.Value()),
                                         {.before = ProgressGap});
    }

    button.Value()->SetFocusable(false);
    item.box = Move(button.Value());
    item.progress = Move(progress.Value());
    return done ? Made::Success(SharedPtr<ui::Element>(stack.Value()))
                : Made::Failure(done.Error());
}

Result<SharedPtr<ui::Element>>
AnimationCompositionSectionsPanel::MakeNextButton(Item& item) noexcept {
    using namespace animation_composition_sections_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    const Shown& shown = shown_[item.section];
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto made = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    if (!icon || !made) {
        return Made::Failure(!icon ? icon.Error() : made.Error());
    }

    // 그림은 타임라인의 섹션 상자와 같다.
    ui::VectorImageKey image = ui::icons::Stop;
    Text toolTip(EndsToolTip);
    ui::ColorRef color = ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground);
    if (shown.next != AnimationCompositionNoSection) {
        const bool isSelf = shown.next == item.section;
        image = isSelf          ? LoopIcon
                : shown.isLater ? ui::icons::ChevronRight
                                : ui::icons::ChevronLeft;
        toolTip = isSelf
                      ? Text(RepeatsToolTip)
                      : ContinuesToolTip.Format({{"Name", NameOf(*args_.edits, shown.nextName)}});
    } else if (!shown.nextName.IsNone()) {
        AnimationCompositionDiagnostic missing;
        missing.issue = AnimationCompositionIssue::NextSection;
        image = ui::icons::Error;
        color = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
        toolTip = AnimationCompositionIssueText(missing);
    }

    ui::StyleBrush brush = ui::StyleBrush::SvgForeground(image, NextIconSize);
    brush.fill = color;
    icon.Value()->SetDesiredSize(NextIconSize);
    auto done = icon.Value()->SetStyleBrush(brush);
    ui::ComboButton* const button = made.Value().Get();
    if (done) {
        done = button->Construct(
            {.content = icon.Value(),
             .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                 [weak = WeakPtr<AnimationCompositionSectionsPanel>(SharedFromThis()),
                  number = shown.number, button]() noexcept {
                     const SharedPtr<AnimationCompositionSectionsPanel> self = weak.Lock();
                     return self ? self->MakeNextMenu(number, *button)
                                 : Made::Failure(ErrorCode::NotReady);
                 })});
    }

    if (done) {
        done =
            button->SetThemeComboStyle(ui::SimpleComboBoxStyleName, ui::DefaultSimpleComboBoxStyle);
    }

    if (done) {
        done = ui::SetTextToolTip(*button, allocator_, args_.shaper, toolTip);
    }

    button->SetFocusable(false);
    item.next = Move(made.Value());
    return done ? Made::Success(SharedPtr<ui::Element>(item.next)) : Made::Failure(done.Error());
}

Result<SharedPtr<ui::Element>>
AnimationCompositionSectionsPanel::MakeNextMenu(uint32 number, ui::ComboButton& button) noexcept {
    using namespace animation_composition_sections_panel;
    using Made = Result<SharedPtr<ui::Element>>;
    if (args_.edits == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, button, args_.shaper, button);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &button);
    const auto add = [&](Text&& label, const Optional<uint32>& next, bool isChosen) noexcept {
        menu.AddEntry(label, {.execute = Delegate<void()>::CreateWeakLambda(
                                  SharedFromThis(),
                                  [this, number, next]() noexcept {
                                      if (args_.commands != nullptr) {
                                          args_.commands->SetNext(number, next);
                                      }
                                  }),
                              .isChecked = Delegate<bool()>::CreateLambda(
                                  [isChosen]() noexcept { return isChosen; }),
                              .check = ui::MenuCheckKind::Radio});
    };

    // 줄은 목록이 열린 동안 다시 짓지 않지만 섹션은 바뀔 수 있다. 지금 것을 읽는다.
    (void)args_.edits->Revision();
    const Span<const AnimationCompositionSection> sections = args_.edits->Stored().Sections();
    const Optional<uint32> own = args_.edits->FindStoredSection(number);
    const Name chosen = own ? sections[*own].nextSection : Name{};
    add(Text(NoneText), {}, own && chosen.IsNone());
    bool isFound = false;
    for (uint32 index = 0; index < sections.Size(); ++index) {
        // 겹친 이름은 앞의 것을 가리킨다.
        const bool isChosen = own && !isFound && !chosen.IsNone() && sections[index].name == chosen;
        isFound = isFound || isChosen;
        add(NameOf(*args_.edits, sections[index].name),
            Optional<uint32>(args_.edits->SectionNumber(index)), isChosen);
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

// ---- 미리 보기 ----

void AnimationCompositionSectionsPanel::Pick(uint32 number, uint32 head) noexcept {
    if (args_.preview != nullptr) {
        args_.preview->GoToSection(number, Optional<uint32>(head));
    }

    args_.onPicked.ExecuteIfBound(number);
}

Optional<usize> AnimationCompositionSectionsPanel::FindPlayedItem() const noexcept {
    if (!args_.preview->Time()) {
        return {};
    }

    // 도는 판은 문서보다 늦을 수 있다. 번호로 견준다.
    const AnimationCompositionPlayState& state = args_.preview->State();
    const Span<const uint32> steps = state.Path().Steps();
    const uint32 number = state.NumberOf(state.Place().section);
    const uint32 head = state.IsPreviewingAll() || steps.IsEmpty() ? AnimationCompositionNoSection
                                                                   : state.NumberOf(steps[0]);
    Optional<usize> first;
    for (usize index = 0; index < items_.Size(); ++index) {
        const Item& item = items_[index];
        if (shown_[item.section].number != number) {
            continue;
        }

        if (shown_[chains_.Sections(item.row)[0]].number == head) {
            return Optional<usize>(index);
        }

        first = first ? first : Optional<usize>(index);
    }

    return first;
}

void AnimationCompositionSectionsPanel::ShowProgress() noexcept {
    const Optional<usize> played = FindPlayedItem();
    if (played_ && !(played == played_)) {
        items_[*played_].progress->SetVisibility(ui::Visibility::Hidden);
    }

    played_ = played;
    if (!played) {
        return;
    }

    const AnimationCompositionPlayState& state = args_.preview->State();
    const AnimationCompositionTimelineSection& section = state.Sections()[state.Place().section];
    const float length = section.end - section.start;
    ui::ProgressBar& progress = *items_[*played].progress;
    progress.SetVisibility(ui::Visibility::HitTestInvisible);
    // 0과 1 사이의 값은 늘 받는다.
    (void)progress.SetValue(
        length > 0.0f ? math::Clamp((state.Place().time - section.start) / length, 0.0f, 1.0f)
                      : 0.0f);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
