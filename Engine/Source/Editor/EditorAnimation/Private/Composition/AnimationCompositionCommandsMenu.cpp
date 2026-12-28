#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionCommands.h"

#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineTrackArea.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionEdits.h"
#include "../Timeline/AnimationTimelineItem.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/AssetPickerConfig.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Numeric/NumericKind.h>
#include <UiFramework/Popups/TextEntryPopup.h>

// 오른쪽 메뉴와 섹션 이름 팝업의 내용이다(Docs/Design/AnimationComposition 13.14.6절).
namespace rocks::editor {

namespace animation_composition_commands_menu {

constexpr Vec2 ReplacePickerSize{300.0f, 300.0f};
constexpr float TimeBoxWidth = 80.0f;
// Section Time 칸에 보이는 소수 자리와 그 단위다.
constexpr int32 TimeDigits = 4;
constexpr double TimeUnits = 10000.0;

constexpr TextLiteral SectionHeading =
    Loc("AnimationCompositionEditor.Menu.Section", "Section",
        {.note = "Menu section with the commands of a composition section."});
constexpr TextLiteral SegmentHeading =
    Loc("AnimationCompositionEditor.Menu.Segment", "Segment",
        {.note = "Menu section with the commands of a composition segment."});
constexpr TextLiteral SlotHeading = Loc("AnimationCompositionEditor.Menu.Slot", "Slot",
                                        {.note = "Menu section with the commands of a slot."});
constexpr TextLiteral ElementsHeading =
    Loc("AnimationCompositionEditor.Menu.Elements", "Elements",
        {.note = "Menu section for all sections and notifies of a composition."});
constexpr TextLiteral TimelineHeading =
    Loc("AnimationCompositionEditor.Menu.Timeline", "Timeline Options");

constexpr TextLiteral NewSectionText =
    Loc("AnimationCompositionEditor.Section.New", "New Section\xE2\x80\xA6");
constexpr TextLiteral NewSectionToolTip =
    Loc("AnimationCompositionEditor.Section.NewToolTip", "Adds a section at this time.");
constexpr TextLiteral DeleteSectionText =
    Loc("AnimationCompositionEditor.Section.Delete", "Delete Section");
constexpr TextLiteral RenameText =
    Loc("AnimationCompositionEditor.Section.Rename", "Rename\xE2\x80\xA6");
constexpr TextLiteral SectionTimeText =
    Loc("AnimationCompositionEditor.Section.TimeField", "Section Time");
constexpr TextLiteral SectionFrameText =
    Loc("AnimationCompositionEditor.Section.FrameField", "Section Frame");
constexpr TextLiteral SectionNameText =
    Loc("AnimationCompositionEditor.Section.NameField", "Section Name");

constexpr TextLiteral DeleteSegmentText =
    Loc("AnimationCompositionEditor.Segment.Delete", "Delete Segment");
constexpr TextLiteral OpenAssetText =
    Loc("AnimationCompositionEditor.Segment.OpenAsset", "Open Asset");
constexpr TextLiteral BrowseAssetText =
    Loc("AnimationCompositionEditor.Segment.BrowseToAsset", "Browse to Asset");
constexpr TextLiteral ReplaceText =
    Loc("AnimationCompositionEditor.Segment.Replace", "Replace Animation\xE2\x80\xA6");
constexpr TextLiteral ReplaceToolTip =
    Loc("AnimationCompositionEditor.Segment.ReplaceToolTip",
        "Changes the animation of the segment. The part it plays is kept where possible.");
constexpr TextLiteral ResetLengthText =
    Loc("AnimationCompositionEditor.Segment.ResetLength", "Reset Segment Length");
constexpr TextLiteral ResetLengthToolTip =
    Loc("AnimationCompositionEditor.Segment.ResetLengthToolTip",
        "Plays the whole animation from its first to its last frame.");

using Commands = AnimationCompositionCommands;

Delegate<bool()> Allows(bool allowed) noexcept {
    return Delegate<bool()>::CreateLambda([allowed]() noexcept { return allowed; });
}

} // namespace animation_composition_commands_menu

Result<SharedPtr<ui::Element>> AnimationCompositionCommands::MakePopup() noexcept {
    if (!workspace_.IsReady()) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    (void)workspace_.edits->Revision();
    return popup_ == Popup::Menu ? MakeMenu() : MakeNamePopup();
}

// ---- 이름 팝업 ----

Result<SharedPtr<ui::Element>> AnimationCompositionCommands::MakeNamePopup() noexcept {
    using namespace animation_composition_commands_menu;
    using Made = Result<SharedPtr<ui::Element>>;
    auto popup = SharedPtr<ui::TextEntryPopup>::TryMake(allocator_, allocator_, workspace_.shaper,
                                                        workspace_.platform);
    if (!popup) {
        return Made::Failure(popup.Error());
    }

    const bool isNew = popup_ == Popup::NewSection;
    const Optional<uint32> section =
        !isNew && named_ ? workspace_.edits->FindSection(*named_) : Optional<uint32>();
    if (!isNew && !section) {
        return Made::Failure(ErrorCode::NotFound);
    }

    const Text name =
        section ? workspace_.edits->NameText(workspace_.edits->Draft().Sections()[*section].name)
                : Text();
    const WeakPtr<AnimationCompositionCommands> weak = WeakFromThis();
    auto ready = popup.Value()->Initialize(
        {.label = Text(SectionNameText),
         .text = name.SourcePattern(),
         .fontSize = ui::NormalFontSize,
         .verify = ui::TextEntryPopup::Verifier::CreateLambda([weak](StringView typed) noexcept {
             const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
             if (!self || !self->workspace_.IsReady()) {
                 return Text();
             }

             const bool adds = self->popup_ == Popup::NewSection;
             Text problem =
                 self->sections_.NameProblem(typed, adds ? Optional<uint32>() : self->named_);
             return adds && problem.IsEmpty() ? self->sections_.AddProblem(self->newTime_)
                                              : Move(problem);
         }),
         .onCommitted = Delegate<void(StringView)>::CreateLambda([weak](StringView typed) noexcept {
             if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                 self->CommitName(typed);
             }
         })});
    return ready ? Made::Success(SharedPtr<ui::Element>(popup.Value()))
                 : Made::Failure(ready.Error());
}

void AnimationCompositionCommands::CommitName(StringView name) noexcept {
    if (!workspace_.IsReady()) {
        return;
    }

    // 닫으면 상자가 사라져 글도 사라진다. 먼저 쓴다.
    const SharedPtr<AnimationTimelineView> timeline = workspace_.timeline;
    if (popup_ == Popup::NewSection) {
        sections_.Add(name, newTime_);
    } else if (named_) {
        sections_.Rename(*named_, name);
    }

    timeline->TrackArea().Menu()->Close();
}

// ---- 오른쪽 메뉴 ----

Result<SharedPtr<ui::Element>> AnimationCompositionCommands::MakeMenu() noexcept {
    using namespace animation_composition_commands_menu;
    using Made = Result<SharedPtr<ui::Element>>;
    AnimationTimelineTrackArea& area = workspace_.timeline->TrackArea();
    auto context = ui::MenuContext::ForElement(allocator_, area, workspace_.shaper, *area.Menu());
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), area.Menu());
    const uint32 number = NumberOfTrackItem(spot_.item);
    if (KindOfTrackItem(spot_.item) == AnimationTimelineItemKind::Section) {
        AddSectionItems(menu, number);
    } else if (KindOfTrackItem(spot_.item) == AnimationTimelineItemKind::Segment) {
        AddSegmentItems(menu, number);
    } else {
        AddTrackItems(menu);
    }

    menu.BeginSection(Text(TimelineHeading));
    workspace_.timeline->FillOptionsMenu(menu);
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void AnimationCompositionCommands::AddCommand(ui::MenuBuilder& menu, Guid command,
                                              const Text& label) noexcept {
    if (menuCommands_) {
        menu.AddCommand(command, *menuCommands_, ui::MenuCheckKind::None, {}, label);
    }
}

void AnimationCompositionCommands::AddNewSection(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_commands_menu;
    Text problem = sections_.AddProblem(spot_.time);
    const bool canAdd = problem.IsEmpty();
    menu.AddEntry(Text(NewSectionText),
                  {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                       const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           self->named_.Reset();
                           self->newTime_ = self->spot_.time;
                           self->OpenPopup(Popup::NewSection, self->spot_.position,
                                           self->spot_.user);
                       }
                   }),
                   .canExecute = Allows(canAdd),
                   .toolTip = canAdd ? Text(NewSectionToolTip) : Move(problem)});
}

void AnimationCompositionCommands::AddSectionItems(ui::MenuBuilder& menu, uint32 number) noexcept {
    using namespace animation_composition_commands_menu;
    menu.BeginSection(Text(SectionHeading));
    AddNewSection(menu);
    menu.AddEntry(Text(DeleteSectionText),
                  {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                       const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           self->sections_.Remove();
                       }
                   }),
                   .canExecute = Allows(sections_.CanRemove())});
    if (!(sections_.OnlySelected() == Optional<uint32>(number))) {
        return;
    }

    AddCommand(menu, GenericRenameCommand, Text(RenameText));
    // 첫 섹션은 늘 0초다.
    const AnimationCompositionEdits& edits = *workspace_.edits;
    if (edits.CanEdit() &&
        !(edits.FindSection(number) == Optional<uint32>(edits.Draft().FirstSection()))) {
        AddSectionTime(menu, number, false);
        AddSectionTime(menu, number, true);
    }
}

void AnimationCompositionCommands::AddSectionTime(ui::MenuBuilder& menu, uint32 number,
                                                  bool isFrame) noexcept {
    using namespace animation_composition_commands_menu;
    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    const Optional<uint32> section = workspace_.edits->FindSection(number);
    const double rate = workspace_.edits->TimelineRate().AsDecimal();
    const double first = 1.0 / rate;
    const double last = draft.Length() - first;
    if (!section || !(last > first)) {
        return;
    }

    auto made = SharedPtr<ui::SpinBox>::TryMake(allocator_, allocator_, workspace_.shaper,
                                                workspace_.platform);
    if (!made) {
        Log::Warning(LogEditorAnimation, "The time of the section could not be shown: {Error}",
                     ErrorCodeName(made.Error()));
        return;
    }

    ui::SpinBox& box = *made.Value();
    // 보이는 글과 값이 같아야 고치지 않은 확정을 가려낼 수 있다.
    const double time = draft.Sections()[*section].startTime;
    const double value =
        isFrame ? math::Round(time * rate) : math::Round(time * TimeUnits) / TimeUnits;
    auto ready = box.Initialize(ui::SmallFontSize);
    ready = ready ? box.SetNumericKind(isFrame ? ui::NumericKind::Int32 : ui::NumericKind::Double)
                  : Move(ready);
    ready =
        ready ? box.SetFractionalDigits(isFrame ? 0 : 1, isFrame ? 0 : TimeDigits) : Move(ready);
    ready = ready ? box.SetValueRange(isFrame ? Optional<double>(1.0) : Optional<double>(first),
                                      isFrame ? Optional<double>(math::Floor(last * rate + 0.5))
                                              : Optional<double>(last))
                  : Move(ready);
    ready = ready ? box.SetMinDesiredWidth(TimeBoxWidth) : Move(ready);
    ready = ready ? box.SetValue(value) : Move(ready);
    if (!ready) {
        Log::Warning(LogEditorAnimation, "The time of the section could not be shown: {Error}",
                     ErrorCodeName(ready.Error()));
        return;
    }

    // 끌거나 굴릴 때마다 실행 취소 단계가 생기지 않게 글로만 고친다.
    box.SetSliderEnabled(false);
    box.SetWheelEnabled(false);
    box.SetRevertTextOnEscape(true);
    box.SetOnCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak = WeakFromThis(), number, isFrame,
         shown = box.Value()](double typed, ui::SpinCommitReason reason) noexcept {
            if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                self->CommitSectionTime(number, shown, typed, isFrame, reason);
            }
        }));
    menu.AddWidget(Text(isFrame ? SectionFrameText : SectionTimeText),
                   SharedPtr<ui::Element>(made.Value()));
}

void AnimationCompositionCommands::CommitSectionTime(uint32 number, double shown, double typed,
                                                     bool isFrame,
                                                     ui::SpinCommitReason reason) noexcept {
    const bool isEnter = reason == ui::SpinCommitReason::Enter;
    if (!workspace_.IsReady() || (!isEnter && reason != ui::SpinCommitReason::FocusLost)) {
        return;
    }

    if (typed != shown) {
        const double rate = workspace_.edits->TimelineRate().AsDecimal();
        sections_.SetTime(number, isFrame ? typed / rate : typed);
    }

    if (isEnter && workspace_.IsReady()) {
        // 다른 칸의 값이 옛것이 되므로 메뉴를 닫는다.
        workspace_.timeline->TrackArea().Menu()->Close();
    }
}

// ---- 세그먼트 ----

void AnimationCompositionCommands::AddSegmentItems(ui::MenuBuilder& menu, uint32 number) noexcept {
    using namespace animation_composition_commands_menu;
    menu.BeginSection(Text(SegmentHeading));
    AddCommand(menu, GenericCutCommand);
    AddCommand(menu, GenericCopyCommand);
    AddCommand(menu, GenericPasteCommand);
    AddCommand(menu, GenericDuplicateCommand);
    const WeakPtr<AnimationCompositionCommands> weak = WeakFromThis();
    menu.AddEntry(Text(DeleteSegmentText),
                  {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                       const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           self->segments_.Remove();
                       }
                   }),
                   .canExecute = Allows(segments_.CanRemove())});
    menu.AddSeparator();
    const auto at = workspace_.edits->FindSegment(number);
    if (at && workspace_.timeline->Lanes().SelectedCount() == 1) {
        const AssetId clip = workspace_.edits->SegmentClip(at->track, at->segment);
        AddAssetEntry(menu, OpenAssetText, openAsset_, clip);
        AddAssetEntry(menu, BrowseAssetText, browseAsset_, clip);
        AddReplace(menu, number);
    }

    menu.AddEntry(Text(ResetLengthText),
                  {.execute = Delegate<void()>::CreateLambda([weak]() noexcept {
                       const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           self->segments_.ResetLength();
                       }
                   }),
                   .canExecute = Allows(segments_.CanResetLength()),
                   .toolTip = Text(ResetLengthToolTip)});
}

void AnimationCompositionCommands::AddAssetEntry(ui::MenuBuilder& menu, TextLiteral label,
                                                 const AssetHandler& handler,
                                                 AssetId clip) noexcept {
    const bool opens = &handler == &openAsset_;
    menu.AddEntry(
        Text(label),
        {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis(), clip, opens]() noexcept {
             if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                 (opens ? self->openAsset_ : self->browseAsset_).ExecuteIfBound(clip);
             }
         }),
         .canExecute =
             animation_composition_commands_menu::Allows(handler.IsBound() && !clip.IsNull())});
}

void AnimationCompositionCommands::AddReplace(ui::MenuBuilder& menu, uint32 number) noexcept {
    using namespace animation_composition_commands_menu;
    const bool canReplace =
        workspace_.edits->CanEdit() && browsing_ != nullptr && browsing_->CanMakeAssetPicker();
    menu.AddSubMenu(
        Text(ReplaceText),
        ui::MenuFill::CreateLambda([weak = WeakFromThis(), number](ui::MenuBuilder& sub) noexcept {
            const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
            return self ? self->FillReplace(sub, number) : Result<void>::Success();
        }),
        {.canExecute = Allows(canReplace), .toolTip = Text(ReplaceToolTip)});
}

Result<void> AnimationCompositionCommands::FillReplace(ui::MenuBuilder& menu,
                                                       uint32 number) noexcept {
    using namespace animation_composition_commands_menu;
    if (!workspace_.IsReady() || browsing_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    const WeakPtr<AnimationCompositionCommands> weak = WeakFromThis();
    const auto choose = [weak, number](Span<const AssetId> chosen) noexcept {
        const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
        if (!self || !self->workspace_.IsReady() || chosen.IsEmpty()) {
            return;
        }

        const AssetId clip = chosen[0];
        // 닫으면 목록이 사라진다. 고른 것을 떠 둔 뒤 닫는다.
        self->workspace_.timeline->TrackArea().Menu()->Close();
        self->segments_.ReplaceClip(number, clip);
    };
    const TypeId types[] = {ObjectTypeIdOf<AnimationClip>()};
    const auto at = workspace_.edits->FindSegment(number);
    auto picker = browsing_->MakeAssetPicker(
        {.types = types,
         .filter = AssetPickerFilter::CreateLambda([weak, number](AssetId clip) noexcept {
             const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
             return self && self->workspace_.IsReady() &&
                    self->segments_.CouldReplace(number, clip);
         }),
         .selection = AssetPickerSelectionMode::Single,
         .view = AssetPickerViewMode::List,
         .initialSelection = at ? workspace_.edits->SegmentClip(at->track, at->segment) : AssetId{},
         .onSelected = AssetPickerCallback::CreateLambda(choose),
         .onConfirmed = AssetPickerCallback::CreateLambda(choose)});
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto built = box.Value()->TryAddChild(picker.Value());
    built = built ? box.Value()->SetWidthOverride(ReplacePickerSize.x) : Move(built);
    built = built ? box.Value()->SetHeightOverride(ReplacePickerSize.y) : Move(built);
    if (built) {
        menu.AddWidget(Text(), SharedPtr<ui::Element>(box.Value()));
    }

    return built;
}

// ---- 빈 곳 ----

void AnimationCompositionCommands::AddTrackItems(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_commands_menu;
    menu.BeginSection();
    if (spot_.track) {
        AddCommand(menu, GenericPasteCommand);
    }

    AddNewSection(menu);
    menu.BeginSection(Text(SlotHeading));
    if (spot_.track) {
        slots_.FillTrackMenu(menu, *spot_.track);
    } else {
        slots_.FillNewSlot(menu);
    }

    menu.BeginSection(Text(ElementsHeading));
    slots_.FillElementLinks(menu);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
