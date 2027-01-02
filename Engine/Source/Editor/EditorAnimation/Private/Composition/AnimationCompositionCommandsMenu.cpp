#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionCommands.h"

#include "../EditorAnimationLog.h"
#include "../Curves/AnimationCurveCommands.h"
#include "../Events/AnimationEventCommands.h"
#include "../Timeline/AnimationTimelineMenuNumber.h"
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
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextEntryPopup.h>

// 오른쪽 메뉴와 섹션 이름 팝업의 내용이다(Docs/Design/AnimationComposition 13.14.6절).
namespace rocks::editor {

namespace animation_composition_commands_menu {

constexpr Vec2 ReplacePickerSize{300.0f, 300.0f};
// Section Time 칸에 보이는 소수 자리다.
constexpr int32 TimeDigits = 4;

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
constexpr TextLiteral ParentHeading =
    Loc("AnimationCompositionEditor.Menu.Parent", "Parent",
        {.note = "Menu section with the commands for the parent of a child composition."});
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

constexpr TextLiteral DeleteEventText = Loc("AnimationEvents.Menu.Delete", "Delete Event");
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
constexpr TextLiteral ReplaceChildToolTip =
    Loc("AnimationCompositionEditor.Segment.ReplaceChildToolTip",
        "Changes the animation here only. All segments that use the same animation of the parent "
        "change together.");
constexpr TextLiteral RevertText =
    Loc("AnimationCompositionEditor.Segment.Revert", "Revert To Parent");
constexpr TextLiteral RevertToolTip =
    Loc("AnimationCompositionEditor.Segment.RevertToolTip",
        "Uses the animation of the parent again, in all segments that use it.");
constexpr TextLiteral FindParentText = Loc("AnimationCompositionEditor.Parent.Find", "Find Parent");
constexpr TextLiteral FindParentToolTip =
    Loc("AnimationCompositionEditor.Parent.FindToolTip", "Shows the parent in the Asset Browser.");
constexpr TextLiteral EditParentText = Loc("AnimationCompositionEditor.Parent.Edit", "Edit Parent");
constexpr TextLiteral EditParentToolTip =
    Loc("AnimationCompositionEditor.Parent.EditToolTip",
        "Opens the parent to change the layout of this composition.");
constexpr TextLiteral DetachText =
    Loc("AnimationCompositionEditor.Parent.Detach", "Detach From Parent");
constexpr TextLiteral DetachToolTip =
    Loc("AnimationCompositionEditor.Parent.DetachToolTip",
        "Keeps the current content and removes the parent. Later changes to the parent no longer "
        "affect this composition.");
constexpr StringView DetachTitle = "Detach From Parent";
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
    } else if (KindOfTrackItem(spot_.item) == AnimationTimelineItemKind::Event) {
        AddEventItems(menu);
    } else if (spot_.eventTrack) {
        AddEventTrackItems(menu);
    } else if (spot_.curve) {
        curves_->FillMenu(menu, spot_.curve);
    } else {
        AddTrackItems(menu);
    }

    if (workspace_.edits->IsChild()) {
        AddParentItems(menu);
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

    const double time = draft.Sections()[*section].startTime;
    const double unit = isFrame ? rate : 1.0;
    auto added = AddAnimationTimelineMenuNumber(
        menu, workspace_.timeline, workspace_.shaper, workspace_.platform, allocator_,
        {.label = Text(isFrame ? SectionFrameText : SectionTimeText),
         .value = Optional<double>(time * unit),
         .minimum = isFrame ? 1.0 : first,
         .maximum = isFrame ? math::Floor(last * rate + 0.5) : last,
         .digits = isFrame ? 0 : TimeDigits,
         .onTyped = Delegate<void(double)>::CreateLambda(
             [weak = WeakFromThis(), number, unit](double typed) noexcept {
                 const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                 if (self && self->workspace_.IsReady()) {
                     self->sections_.SetTime(number, typed / unit);
                 }
             })});
    if (!added) {
        Log::Warning(LogEditorAnimation, "The time of the section could not be shown: {Error}",
                     ErrorCodeName(added.Error()));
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
        AddAssetEntry(menu, OpenAssetText, {}, &AnimationCompositionCommands::openAsset_, clip);
        AddAssetEntry(menu, BrowseAssetText, {}, &AnimationCompositionCommands::browseAsset_, clip);
        AddReplace(menu, number);
        if (workspace_.edits->IsChild()) {
            AddRevert(menu, number);
        }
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

void AnimationCompositionCommands::AddAssetEntry(
    ui::MenuBuilder& menu, TextLiteral label, Text&& toolTip,
    AssetHandler AnimationCompositionCommands::* handler, AssetId asset) noexcept {
    menu.AddEntry(Text(label),
                  {.execute = Delegate<void()>::CreateLambda(
                       [weak = WeakFromThis(), asset, handler]() noexcept {
                           if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                               ((*self).*handler).ExecuteIfBound(asset);
                           }
                       }),
                   .canExecute = animation_composition_commands_menu::Allows(
                       (this->*handler).IsBound() && !asset.IsNull()),
                   .toolTip = Move(toolTip)});
}

// ---- 파생 컴포지션 ----

void AnimationCompositionCommands::AddParentItems(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_commands_menu;
    menu.BeginSection(Text(ParentHeading));
    const AssetId parent = workspace_.edits->ParentAsset();
    AddAssetEntry(menu, FindParentText, Text(FindParentToolTip),
                  &AnimationCompositionCommands::browseParent_, parent);
    AddAssetEntry(menu, EditParentText, Text(EditParentToolTip),
                  &AnimationCompositionCommands::openParent_, parent);
    menu.AddEntry(Text(DetachText),
                  {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                       const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           (void)self->workspace_.edits->Detach(DetachTitle);
                       }
                   }),
                   .canExecute = Allows(workspace_.edits->CanSubstitute()),
                   .toolTip = Text(DetachToolTip)});
}

void AnimationCompositionCommands::AddRevert(ui::MenuBuilder& menu, uint32 number) noexcept {
    using namespace animation_composition_commands_menu;
    menu.AddEntry(
        Text(RevertText),
        {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis(), number]() noexcept {
             const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
             if (self && self->workspace_.IsReady()) {
                 self->segments_.RevertToParent(number);
             }
         }),
         .canExecute = Allows(segments_.CanRevert(number)),
         .toolTip = Text(RevertToolTip)});
}

void AnimationCompositionCommands::AddReplace(ui::MenuBuilder& menu, uint32 number) noexcept {
    using namespace animation_composition_commands_menu;
    const AnimationCompositionEdits& edits = *workspace_.edits;
    const auto at = edits.FindSegment(number);
    const bool canReplace = at && edits.CanReplaceClip(at->track, at->segment) &&
                            browsing_ != nullptr && browsing_->CanMakeAssetPicker();
    menu.AddSubMenu(
        Text(ReplaceText),
        ui::MenuFill::CreateLambda([weak = WeakFromThis(), number](ui::MenuBuilder& sub) noexcept {
            const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
            return self ? self->FillReplace(sub, number) : Result<void>::Success();
        }),
        {.canExecute = Allows(canReplace),
         .toolTip = Text(edits.IsChild() ? ReplaceChildToolTip : ReplaceToolTip)});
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

// ---- 이벤트 ----

void AnimationCompositionCommands::AddEventItems(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_commands_menu;
    events_->FillEventMenu(menu);
    menu.AddSeparator();
    AddCommand(menu, GenericCutCommand);
    AddCommand(menu, GenericCopyCommand);
    AddCommand(menu, GenericDuplicateCommand);
    // 공용 Delete는 함께 고른 다른 것까지 지운다.
    menu.AddEntry(Text(DeleteEventText),
                  {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
                       const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           const SharedPtr<AnimationEventCommands> events = self->events_;
                           events->Remove();
                       }
                   }),
                   .canExecute = Allows(events_->CanRemove())});
}

void AnimationCompositionCommands::AddEventTrackItems(ui::MenuBuilder& menu) noexcept {
    events_->FillAddMenu(menu, spot_.eventTrack, spot_.time);
    menu.AddSeparator();
    AddCommand(menu, GenericPasteCommand);
    events_->AddPasteAtOriginalTime(menu, spot_.eventTrack);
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
        slots_.FillSlotManager(menu, {});
    }

    menu.BeginSection(Text(ElementsHeading));
    slots_.FillElementLinks(menu);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
