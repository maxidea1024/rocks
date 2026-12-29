#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationCompositionSlotCommands.h"

#include "../EditorAnimationLog.h"
#include "../SkeletonSlots.h"
#include "../Slots/AnimationSlotManagerPanel.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationCompositionCommands.h"
#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"
#include "Preview/AnimationCompositionPreview.h"

#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_composition_slot_commands {

constexpr StringView SetSlotTitle = "Set Slot";
constexpr StringView AddTitle = "Add Slot";
constexpr StringView DuplicateTitle = "Duplicate Slot";
constexpr StringView DeleteTitle = "Delete Slot";
constexpr StringView MoveTitle = "Set as Root Motion Source";
constexpr StringView LinkMethodTitle = "Set Link Method";
constexpr StringView LinkSlotTitle = "Link Elements to Slot";

constexpr TextLiteral SlotNameText =
    Loc("AnimationCompositionEditor.Slot.Name", "Slot Name",
        {.note = "Menu of a slot row. It lists the slots of the skeleton."});
constexpr TextLiteral NewSlotText = Loc("AnimationCompositionEditor.Slot.New", "New Slot");
constexpr TextLiteral NewSlotToolTip = Loc("AnimationCompositionEditor.Slot.NewToolTip",
                                           "Adds a track for another slot of the same slot group.");
constexpr TextLiteral ManagerText =
    Loc("AnimationCompositionEditor.Slot.Manager", "Slot Manager...");
constexpr TextLiteral DuplicateText =
    Loc("AnimationCompositionEditor.Slot.Duplicate", "Duplicate Slot");
constexpr TextLiteral DuplicateToolTip =
    Loc("AnimationCompositionEditor.Slot.DuplicateToolTip",
        "Copies the segments of this slot to the next unused slot of the slot group.");
constexpr TextLiteral DeleteText = Loc("AnimationCompositionEditor.Slot.Delete", "Delete Slot");
constexpr TextLiteral LastSlotText =
    Loc("AnimationCompositionEditor.Slot.Last", "A composition needs at least one slot.");
constexpr TextLiteral PreviewText = Loc("AnimationCompositionEditor.Slot.Preview", "Preview Slot");
constexpr TextLiteral PreviewToolTip =
    Loc("AnimationCompositionEditor.Slot.PreviewToolTip",
        "Shows this slot on the whole body in the viewport. The composition is not changed.");
constexpr TextLiteral RootMotionText =
    Loc("AnimationCompositionEditor.Slot.RootMotion", "Set as Root Motion Source");
constexpr TextLiteral RootMotionToolTip =
    Loc("AnimationCompositionEditor.Slot.RootMotionToolTip",
        "Moves this slot to the first track. Root motion comes from the first track.");
constexpr TextLiteral NoFreeSlotText =
    Loc("AnimationCompositionEditor.Slot.NoneLeft",
        "Every slot of the slot group is already used. Add a slot to the skeleton.");
constexpr TextLiteral UsedText =
    Loc("AnimationCompositionEditor.Slot.Used", "This slot is already used in the composition.");
constexpr TextLiteral UsedLabelText =
    Loc("AnimationCompositionEditor.Slot.UsedLabel", "{Slot} (used by another track)",
        {.note = "A slot in the menu. Choosing it causes a problem that must be fixed later."});
constexpr TextLiteral OtherGroupLabelText =
    Loc("AnimationCompositionEditor.Slot.OtherGroupLabel", "{Slot} (another slot group)",
        {.note = "A slot in the menu. Choosing it causes a problem that must be fixed later."});
constexpr TextLiteral NoNameText = Loc("AnimationCompositionEditor.Slot.NoName", "None");

constexpr TextLiteral LinkMethodText =
    Loc("AnimationCompositionEditor.Links.Method", "Set Elements to",
        {.note = "Submenu: how all sections and notifies follow the segments."});
constexpr TextLiteral LinkMethodToolTip =
    Loc("AnimationCompositionEditor.Links.MethodToolTip",
        "Sets how all sections and notifies move when the segments change.");
constexpr TextLiteral LinkSlotText =
    Loc("AnimationCompositionEditor.Links.Slot", "Link All Elements to Slot");
constexpr TextLiteral LinkSlotToolTip =
    Loc("AnimationCompositionEditor.Links.SlotToolTip",
        "Chooses the slot whose segments all sections and notifies follow.");
constexpr TextLiteral AbsoluteText = Loc("AnimationCompositionEditor.Links.Absolute", "Absolute");
constexpr TextLiteral AbsoluteToolTip = Loc("AnimationCompositionEditor.Links.AbsoluteToolTip",
                                            "They stay at the same time of the composition.");
constexpr TextLiteral RelativeText = Loc("AnimationCompositionEditor.Links.Relative", "Relative");
constexpr TextLiteral RelativeToolTip =
    Loc("AnimationCompositionEditor.Links.RelativeToolTip",
        "They keep their distance in seconds from the start of the segment.");
constexpr TextLiteral ProportionalText =
    Loc("AnimationCompositionEditor.Links.Proportional", "Proportional");
constexpr TextLiteral ProportionalToolTip =
    Loc("AnimationCompositionEditor.Links.ProportionalToolTip",
        "They keep their relative position within the segment.");

constexpr TextLiteral QuestionTitle =
    Loc("AnimationCompositionEditor.Question.Title", "Animation Composition Editor");
constexpr TextLiteral DeleteSyncText =
    Loc("AnimationCompositionEditor.Question.DeleteSyncSlot",
        "The composition takes its sync markers from the slot ''{Slot}''. If you delete the slot, "
        "the sync markers come from the first track.\n\nDo you want to delete the slot?");

} // namespace animation_composition_slot_commands

struct AnimationCompositionSlotCommands::Choices {
    explicit Choices(Allocator& allocator) noexcept : groups(allocator) {
    }

    Array<AnimationSlotGroup> groups;
};

AnimationCompositionSlotCommands::AnimationCompositionSlotCommands(
    Allocator& allocator, AnimationCompositionCommands& owner,
    const AnimationCompositionWorkspace& workspace) noexcept
    : allocator_(allocator), owner_(owner), workspace_(workspace), question_(allocator) {
}

void AnimationCompositionSlotCommands::CancelQuestion() noexcept {
    question_.Cancel();
}

bool AnimationCompositionSlotCommands::CanEdit() const noexcept {
    if (!workspace_.IsReady()) {
        return false;
    }

    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)workspace_.edits->Revision();
    return workspace_.edits->CanEdit();
}

// ---- 슬롯 목록 ----

Result<SharedPtr<AnimationCompositionSlotCommands::Choices>>
AnimationCompositionSlotCommands::ReadChoices() const noexcept {
    auto made = SharedPtr<Choices>::TryMake(allocator_, allocator_);
    if (!made) {
        return made;
    }

    // 스켈레톤이 없으면 고를 것이 없다. 그 까닭은 편집기가 문제로 보인다.
    if (workspace_.edits->Skeleton().IsNull()) {
        return made;
    }

    if (auto read = ReadSkeletonSlots(*workspace_.packages, workspace_.edits->Skeleton(),
                                      made.Value()->groups);
        !read) {
        Log::Warning(LogEditorAnimation, "The slots of the skeleton could not be read: {Error}",
                     ErrorCodeName(read.Error()));
    }

    return made;
}

const AnimationSlotGroup*
AnimationCompositionSlotCommands::FindGroup(const Choices& choices) const noexcept {
    const Name first = workspace_.edits->Draft().TrackSlot(0);
    const AnimationSlotGroup* standard = nullptr;
    for (const AnimationSlotGroup& group : choices.groups) {
        if (group.slots.Contains(first)) {
            return &group;
        }

        const Text name = workspace_.edits->NameText(group.name);
        standard = standard == nullptr &&
                           NameTextEquals(name.SourcePattern(), DefaultAnimationSlotGroupName)
                       ? &group
                       : standard;
    }

    return standard;
}

bool AnimationCompositionSlotCommands::IsUsed(Name slot) const noexcept {
    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        if (draft.TrackSlot(track) == slot) {
            return true;
        }
    }

    return false;
}

Optional<Name> AnimationCompositionSlotCommands::FindFreeSlot() const noexcept {
    const auto choices = ReadChoices();
    const AnimationSlotGroup* const group = choices ? FindGroup(*choices.Value()) : nullptr;
    if (group == nullptr) {
        return {};
    }

    for (const Name& slot : group->slots) {
        if (!IsUsed(slot)) {
            return Optional<Name>(slot);
        }
    }

    return {};
}

Text AnimationCompositionSlotCommands::SlotLabel(const AnimationSlotGroup& group,
                                                 const AnimationSlotGroup* current, Name slot,
                                                 uint32 track) const noexcept {
    using namespace animation_composition_slot_commands;
    const AnimationCompositionEdits& edits = *workspace_.edits;
    Text name = edits.NameText(slot);
    const Optional<uint32> own = edits.FindTrack(track);
    if (!own || edits.Draft().TrackSlot(*own) == slot) {
        return name;
    }

    if (IsUsed(slot)) {
        return UsedLabelText.Format({{"Slot", Move(name)}});
    }

    // 첫 줄은 그룹을 정하는 줄이다.
    return *own != 0 && &group != current ? OtherGroupLabelText.Format({{"Slot", Move(name)}})
                                          : Move(name);
}

// ---- 메뉴 ----

void AnimationCompositionSlotCommands::FillTrackMenu(ui::MenuBuilder& menu, uint32 track) noexcept {
    using namespace animation_composition_slot_commands;
    if (!workspace_.IsReady()) {
        return;
    }

    const WeakPtr<AnimationCompositionCommands> weak = owner_.WeakFromThis();
    const auto runs = [&](void (AnimationCompositionSlotCommands::*run)(uint32) noexcept) noexcept {
        return Delegate<void()>::CreateLambda([weak, track, run]() noexcept {
            if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                (self->Slots().*run)(track);
            }
        });
    };
    const auto allows = [](bool allowed) noexcept {
        return Delegate<bool()>::CreateLambda([allowed]() noexcept { return allowed; });
    };
    const bool canEdit = CanEdit();
    const bool hasFreeSlot = FindFreeSlot().HasValue();
    const bool isLast = workspace_.edits->Draft().TrackCount() <= 1;
    const bool isFirst = workspace_.edits->FindTrack(track) == Optional<uint32>(0u);
    menu.AddSubMenu(Text(SlotNameText),
                    ui::MenuFill::CreateLambda([weak, track](ui::MenuBuilder& names) noexcept {
                        const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                        return self ? self->Slots().FillSlotNames(names, track)
                                    : Result<void>::Success();
                    }),
                    {.canExecute = allows(canEdit)});
    FillNewSlot(menu);
    FillSlotManager(menu, track);
    menu.AddEntry(Text(DuplicateText),
                  {.execute = runs(&AnimationCompositionSlotCommands::Duplicate),
                   .canExecute = allows(canEdit && hasFreeSlot),
                   .toolTip = Text(hasFreeSlot ? DuplicateToolTip : NoFreeSlotText)});
    menu.AddEntry(Text(DeleteText), {.execute = runs(&AnimationCompositionSlotCommands::Remove),
                                     .canExecute = allows(canEdit && !isLast),
                                     .toolTip = isLast ? Text(LastSlotText) : Text()});
    if (workspace_.preview.Lock()) {
        const WeakPtr<AnimationCompositionPreview>& preview = workspace_.preview;
        menu.AddEntry(Text(PreviewText),
                      {.execute = Delegate<void()>::CreateLambda([preview, track]() noexcept {
                           if (const SharedPtr<AnimationCompositionPreview> self = preview.Lock()) {
                               self->ShowTrack(track);
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([preview, track]() noexcept {
                           const SharedPtr<AnimationCompositionPreview> self = preview.Lock();
                           return self && self->ShownTrack() == track;
                       }),
                       .check = ui::MenuCheckKind::Radio,
                       .toolTip = Text(PreviewToolTip)});
    }

    menu.AddEntry(Text(RootMotionText),
                  {.execute = runs(&AnimationCompositionSlotCommands::MoveToFront),
                   .canExecute = allows(canEdit && !isFirst),
                   .toolTip = Text(RootMotionToolTip)});
}

Result<void> AnimationCompositionSlotCommands::FillSlotNames(ui::MenuBuilder& menu,
                                                             uint32 track) noexcept {
    using namespace animation_composition_slot_commands;
    if (!workspace_.IsReady()) {
        return Result<void>::Success();
    }

    const auto read = ReadChoices();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const SharedPtr<Choices>& choices = read.Value();
    const AnimationSlotGroup* const current = FindGroup(*choices);
    const Optional<uint32> own = workspace_.edits->FindTrack(track);
    const Name chosen = own ? workspace_.edits->Draft().TrackSlot(*own) : Name{};
    for (uint32 group = 0; group < choices->groups.Size(); ++group) {
        const AnimationSlotGroup& listed = choices->groups[group];
        const Text heading = workspace_.edits->NameText(listed.name);
        menu.BeginSection(heading.IsEmpty() ? Text(NoNameText) : heading.Clone());
        for (uint32 index = 0; index < listed.slots.Size(); ++index) {
            const Name slot = listed.slots[index];
            if (slot.IsNone()) {
                continue;
            }

            menu.AddEntry(
                SlotLabel(listed, current, slot, track),
                {.execute = Delegate<void()>::CreateLambda(
                     [weak = owner_.WeakFromThis(), choices, group, index, track]() noexcept {
                         if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                             self->Slots().SetSlot(track, choices->groups[group].slots[index]);
                         }
                     }),
                 .isChecked = Delegate<bool()>::CreateLambda(
                     [isChosen = slot == chosen]() noexcept { return isChosen; }),
                 .check = ui::MenuCheckKind::Radio});
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionSlotCommands::FillNewSlot(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_slot_commands;
    if (!workspace_.IsReady()) {
        return;
    }

    const bool hasFreeSlot = FindFreeSlot().HasValue();
    menu.AddSubMenu(
        Text(NewSlotText),
        ui::MenuFill::CreateLambda([weak = owner_.WeakFromThis()](ui::MenuBuilder& slots) noexcept {
            const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
            return self ? self->Slots().FillGroupSlots(slots) : Result<void>::Success();
        }),
        {.canExecute = Delegate<bool()>::CreateLambda(
             [canAdd = CanEdit() && hasFreeSlot]() noexcept { return canAdd; }),
         .toolTip = Text(hasFreeSlot ? NewSlotToolTip : NoFreeSlotText)});
}

void AnimationCompositionSlotCommands::FillSlotManager(ui::MenuBuilder& menu,
                                                       Optional<uint32> track) noexcept {
    if (!workspace_.IsReady() || !workspace_.openSlotManager.IsBound()) {
        return;
    }

    menu.AddEntry(Text(animation_composition_slot_commands::ManagerText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [weak = owner_.WeakFromThis(), track]() noexcept {
                           if (const SharedPtr<AnimationCompositionCommands> self = weak.Lock()) {
                               self->Slots().OpenManager(track);
                           }
                       }),
                   .toolTip = Text(AnimationSlotManagerOpenToolTip)});
}

void AnimationCompositionSlotCommands::OpenManager(Optional<uint32> track) noexcept {
    if (!workspace_.IsReady()) {
        return;
    }

    (void)workspace_.edits->Revision();
    const Optional<uint32> at = track ? workspace_.edits->FindTrack(*track) : Optional<uint32>();
    workspace_.openSlotManager.ExecuteIfBound(at ? workspace_.edits->Draft().TrackSlot(*at)
                                                 : Name{});
}

Result<void> AnimationCompositionSlotCommands::FillGroupSlots(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_slot_commands;
    if (!workspace_.IsReady()) {
        return Result<void>::Success();
    }

    const auto read = ReadChoices();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const SharedPtr<Choices>& choices = read.Value();
    const AnimationSlotGroup* const current = FindGroup(*choices);
    for (uint32 group = 0; group < choices->groups.Size(); ++group) {
        if (&choices->groups[group] != current) {
            continue;
        }

        for (uint32 index = 0; index < current->slots.Size(); ++index) {
            const Name slot = current->slots[index];
            const bool isUsed = IsUsed(slot);
            if (slot.IsNone()) {
                continue;
            }

            menu.AddEntry(workspace_.edits->NameText(slot),
                          {.execute = Delegate<void()>::CreateLambda(
                               [weak = owner_.WeakFromThis(), choices, group, index]() noexcept {
                                   if (const auto self = weak.Lock()) {
                                       self->Slots().Add(choices->groups[group].slots[index]);
                                   }
                               }),
                           .canExecute = Delegate<bool()>::CreateLambda(
                               [isUsed]() noexcept { return !isUsed; }),
                           .toolTip = isUsed ? Text(UsedText) : Text()});
        }
    }

    return Result<void>::Success();
}

void AnimationCompositionSlotCommands::FillElementLinks(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_slot_commands;
    if (!workspace_.IsReady()) {
        return;
    }

    using Fill = Result<void> (AnimationCompositionSlotCommands::*)(ui::MenuBuilder&) noexcept;
    const auto add = [&](TextLiteral label, TextLiteral toolTip, Fill fill) noexcept {
        menu.AddSubMenu(Text(label),
                        ui::MenuFill::CreateLambda(
                            [weak = owner_.WeakFromThis(), fill](ui::MenuBuilder& sub) noexcept {
                                const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                                return self ? (self->Slots().*fill)(sub) : Result<void>::Success();
                            }),
                        {.canExecute = Delegate<bool()>::CreateLambda(
                             [canEdit = CanEdit()]() noexcept { return canEdit; }),
                         .toolTip = Text(toolTip)});
    };
    add(LinkMethodText, LinkMethodToolTip, &AnimationCompositionSlotCommands::FillLinkMethods);
    if (workspace_.edits->Draft().TrackCount() > 1) {
        add(LinkSlotText, LinkSlotToolTip, &AnimationCompositionSlotCommands::FillLinkSlots);
    }
}

Result<void> AnimationCompositionSlotCommands::FillLinkMethods(ui::MenuBuilder& menu) noexcept {
    using namespace animation_composition_slot_commands;
    struct Row {
        AnimationLinkMethod method;
        TextLiteral label;
        TextLiteral toolTip;
    };
    const Row rows[] = {{AnimationLinkMethod::Absolute, AbsoluteText, AbsoluteToolTip},
                        {AnimationLinkMethod::Relative, RelativeText, RelativeToolTip},
                        {AnimationLinkMethod::Proportional, ProportionalText, ProportionalToolTip}};
    for (const Row& row : rows) {
        menu.AddEntry(Text(row.label),
                      {.execute = Delegate<void()>::CreateLambda(
                           [weak = owner_.WeakFromThis(), method = row.method]() noexcept {
                               if (const auto self = weak.Lock()) {
                                   self->Slots().SetLinkMethods(method);
                               }
                           }),
                       .toolTip = Text(row.toolTip)});
    }

    return Result<void>::Success();
}

Result<void> AnimationCompositionSlotCommands::FillLinkSlots(ui::MenuBuilder& menu) noexcept {
    if (!workspace_.IsReady()) {
        return Result<void>::Success();
    }

    const AnimationCompositionDraft& draft = workspace_.edits->Draft();
    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        const Text name = workspace_.edits->NameText(draft.TrackSlot(track));
        if (name.IsEmpty()) {
            continue;
        }

        menu.AddEntry(name, {.execute = Delegate<void()>::CreateLambda(
                                 [weak = owner_.WeakFromThis(),
                                  number = workspace_.edits->TrackNumber(track)]() noexcept {
                                     const SharedPtr<AnimationCompositionCommands> self =
                                         weak.Lock();
                                     if (!self || !self->Slots().CanEdit()) {
                                         return;
                                     }

                                     const AnimationCompositionEdits& edits =
                                         *self->Slots().workspace_.edits;
                                     if (const auto at = edits.FindTrack(number)) {
                                         self->Slots().LinkToSlot(edits.Draft().TrackSlot(*at));
                                     }
                                 })});
    }

    return Result<void>::Success();
}

// ---- 편집 ----

void AnimationCompositionSlotCommands::SetSlot(uint32 track, Name slot) noexcept {
    const Optional<uint32> at = CanEdit() ? workspace_.edits->FindTrack(track) : Optional<uint32>();
    if (at) {
        (void)workspace_.edits->Edit(animation_composition_slot_commands::SetSlotTitle,
                                     AnimationCompositionDraftEdit::CreateLambda(
                                         [&](AnimationCompositionDraft& draft) noexcept {
                                             return draft.SetTrackSlot(*at, slot);
                                         }));
    }
}

void AnimationCompositionSlotCommands::ShowLastTrack() noexcept {
    const AnimationCompositionEdits& edits = *workspace_.edits;
    ShowAnimationTimelineRow(*workspace_.timeline, *workspace_.rows,
                             ToTrackItemId(AnimationTimelineItemKind::Track,
                                           edits.TrackNumber(edits.Draft().TrackCount() - 1)));
}

void AnimationCompositionSlotCommands::Add(Name slot) noexcept {
    if (!CanEdit()) {
        return;
    }

    const auto done = workspace_.edits->Edit(
        animation_composition_slot_commands::AddTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            const auto added = draft.AddTrack(slot);
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }));
    if (done && workspace_.IsReady()) {
        ShowLastTrack();
    }
}

void AnimationCompositionSlotCommands::Duplicate(uint32 track) noexcept {
    const Optional<uint32> at = CanEdit() ? workspace_.edits->FindTrack(track) : Optional<uint32>();
    const Optional<Name> slot = at ? FindFreeSlot() : Optional<Name>();
    if (!slot) {
        return;
    }

    const auto done = workspace_.edits->Edit(
        animation_composition_slot_commands::DuplicateTitle,
        AnimationCompositionDraftEdit::CreateLambda([&](AnimationCompositionDraft& draft) noexcept {
            const auto added = draft.DuplicateTrack(*at, *slot);
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }));
    if (done && workspace_.IsReady()) {
        ShowLastTrack();
    }
}

bool AnimationCompositionSlotCommands::GivesSyncMarkers(uint32 track) const noexcept {
    const AnimationCompositionEdits& edits = *workspace_.edits;
    bool hasGroup = false;
    (void)edits.ReadComposition(Delegate<void(const AnimationComposition&)>::CreateLambda(
        [&hasGroup](const AnimationComposition& composition) noexcept {
            hasGroup = !composition.syncGroup.IsNone();
        }));
    if (!hasGroup) {
        return false;
    }

    // 빈 syncSlot은 첫 줄이다. 두 줄이 같은 슬롯이면 앞의 줄이다.
    const AnimationCompositionDraft& draft = edits.Draft();
    const Name slot = draft.SyncSlot();
    uint32 source = 0;
    while (!slot.IsNone() && source < draft.TrackCount() && !(draft.TrackSlot(source) == slot)) {
        ++source;
    }

    return source == track;
}

void AnimationCompositionSlotCommands::Remove(uint32 track) noexcept {
    using namespace animation_composition_slot_commands;
    const Optional<uint32> at = CanEdit() ? workspace_.edits->FindTrack(track) : Optional<uint32>();
    if (!at) {
        return;
    }

    if (!GivesSyncMarkers(*at)) {
        RemoveNow(track);
        return;
    }

    const auto asked = question_.Open(
        *workspace_.timeline, workspace_.shaper,
        {.title = Text(QuestionTitle),
         .message = DeleteSyncText.Format(
             {{"Slot", workspace_.edits->NameText(workspace_.edits->Draft().TrackSlot(*at))}})},
        EditorQuestion::Answer::CreateLambda(
            [weak = owner_.WeakFromThis(), track](ui::AppReturnType answer) noexcept {
                const SharedPtr<AnimationCompositionCommands> self = weak.Lock();
                if (self && answer == ui::AppReturnType::Yes) {
                    self->Slots().RemoveNow(track);
                }
            }));
    if (!asked) {
        Log::Warning(LogEditorAnimation,
                     "The question about the sync slot could not be shown: "
                     "{Error}",
                     ErrorCodeName(asked.Error()));
        workspace_.onNotice.ExecuteIfBound(AnimationCompositionEditErrorText(asked.Error()));
    }
}

void AnimationCompositionSlotCommands::RemoveNow(uint32 track) noexcept {
    // 묻는 동안 줄이 없어졌을 수 있다.
    const Optional<uint32> at = CanEdit() ? workspace_.edits->FindTrack(track) : Optional<uint32>();
    if (at) {
        (void)workspace_.edits->Edit(
            animation_composition_slot_commands::DeleteTitle,
            AnimationCompositionDraftEdit::CreateLambda(
                [&](AnimationCompositionDraft& draft) noexcept { return draft.RemoveTrack(*at); }));
    }
}

void AnimationCompositionSlotCommands::MoveToFront(uint32 track) noexcept {
    const Optional<uint32> at = CanEdit() ? workspace_.edits->FindTrack(track) : Optional<uint32>();
    if (at) {
        (void)workspace_.edits->Edit(animation_composition_slot_commands::MoveTitle,
                                     AnimationCompositionDraftEdit::CreateLambda(
                                         [&](AnimationCompositionDraft& draft) noexcept {
                                             return draft.MoveTrackToFront(*at);
                                         }));
    }
}

void AnimationCompositionSlotCommands::SetLinkMethods(AnimationLinkMethod method) noexcept {
    if (CanEdit()) {
        (void)workspace_.edits->Edit(animation_composition_slot_commands::LinkMethodTitle,
                                     AnimationCompositionDraftEdit::CreateLambda(
                                         [method](AnimationCompositionDraft& draft) noexcept {
                                             draft.SetLinkMethods(method);
                                             return Result<void>::Success();
                                         }));
    }
}

void AnimationCompositionSlotCommands::LinkToSlot(Name slot) noexcept {
    if (CanEdit()) {
        (void)workspace_.edits->Edit(animation_composition_slot_commands::LinkSlotTitle,
                                     AnimationCompositionDraftEdit::CreateLambda(
                                         [&slot](AnimationCompositionDraft& draft) noexcept {
                                             return draft.SetLinkSlots(slot);
                                         }));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
