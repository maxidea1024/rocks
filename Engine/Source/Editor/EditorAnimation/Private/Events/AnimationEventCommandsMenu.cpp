#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationEventCommands.h"

#include "../AnimationNameSearch.h"
#include "../Details/AnimationNamePicker.h"
#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineMenuNumber.h"
#include "../Timeline/AnimationTimelineTrackArea.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationEventEditing.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 이벤트와 이벤트 트랙의 메뉴다(Docs/Design/AnimationComposition 13.16.7절).
namespace rocks::editor {

namespace animation_event_commands_menu {

// 칸에 보일 소수 자리다. 가중치의 기본값이 0.00001이다.
constexpr int32 TimeDigits = 4;
constexpr int32 WeightDigits = 5;

constexpr TextLiteral EventHeading =
    Loc("AnimationEvents.Menu.Event", "Event",
        {.note = "Menu section with the commands of the selected animation events."});
constexpr TextLiteral TrackHeading =
    Loc("AnimationEvents.Menu.Track", "Event Track",
        {.note = "Menu section with the commands of a row that holds animation events."});

constexpr TextLiteral AddText = Loc("AnimationEvents.Menu.Add", "Add Event\xE2\x80\xA6");
constexpr TextLiteral AddToolTip =
    Loc("AnimationEvents.Menu.AddToolTip", "Adds an event at this time.");
constexpr TextLiteral AddRangedText =
    Loc("AnimationEvents.Menu.AddRanged", "Add Ranged Event\xE2\x80\xA6");
constexpr TextLiteral AddRangedToolTip =
    Loc("AnimationEvents.Menu.AddRangedToolTip",
        "Adds an event with a duration. It starts at this time and is one frame long.");
constexpr TextLiteral PasteOriginalText =
    Loc("AnimationEvents.Menu.PasteAtOriginalTime", "Paste at Original Time");
constexpr TextLiteral PasteOriginalToolTip =
    Loc("AnimationEvents.Menu.PasteAtOriginalTimeToolTip",
        "Pastes the copied events at the times that they were copied from.");

constexpr TextLiteral TimeText = Loc("AnimationEvents.Menu.Time", "Event Time");
constexpr TextLiteral FrameText = Loc("AnimationEvents.Menu.Frame", "Event Frame");
constexpr TextLiteral DurationText = Loc("AnimationEvents.Menu.Duration", "Duration");
constexpr TextLiteral DurationFramesText =
    Loc("AnimationEvents.Menu.DurationInFrames", "Duration in Frames");
constexpr TextLiteral WeightText =
    Loc("AnimationEvents.Menu.TriggerWeight", "Minimum Trigger Weight",
        {.note = "The event does not fire while the weight of the animation is lower."});
constexpr TextLiteral ImmediateText = Loc("AnimationEvents.Menu.Immediate", "Make Immediate");
constexpr TextLiteral ImmediateToolTip =
    Loc("AnimationEvents.Menu.ImmediateToolTip",
        "Calls the handlers at the exact time of the event. If a handler jumps to another section, "
        "the rest of the frame plays there. Immediate events cost more than normal events.");
constexpr TextLiteral ReplaceText = Loc("AnimationEvents.Menu.Replace", "Replace with\xE2\x80\xA6");
constexpr TextLiteral ReplaceToolTip =
    Loc("AnimationEvents.Menu.ReplaceToolTip",
        "Changes the names of the selected events. Everything else is kept.");

constexpr TextLiteral AddTrackText = Loc("AnimationEvents.Menu.AddTrack", "Add Event Track");
constexpr TextLiteral InsertTrackText =
    Loc("AnimationEvents.Menu.InsertTrack", "Insert Event Track");
constexpr TextLiteral InsertTrackToolTip =
    Loc("AnimationEvents.Menu.InsertTrackToolTip", "Adds an event track above this one.");
constexpr TextLiteral RenameTrackText = Loc("AnimationEvents.Menu.RenameTrack", "Rename");
constexpr TextLiteral RemoveTrackText =
    Loc("AnimationEvents.Menu.RemoveTrack", "Remove Event Track");
constexpr TextLiteral RemoveTrackToolTip =
    Loc("AnimationEvents.Menu.RemoveTrackToolTip",
        "Removes the track. Its events move to the track next to it.");
constexpr TextLiteral LastTrackText =
    Loc("AnimationEvents.Menu.LastTrack", "The last event track cannot be removed.");
constexpr TextLiteral TracksFullText =
    Loc("AnimationEvents.Menu.TracksFull", "The asset cannot have more event tracks.");

Delegate<bool()> Allows(bool allowed) noexcept {
    return Delegate<bool()>::CreateLambda([allowed]() noexcept { return allowed; });
}

void WarnNotShown(ErrorCode error) noexcept {
    Log::Warning(LogEditorAnimation, "A value of the event could not be shown in the menu: {Error}",
                 ErrorCodeName(error));
}

} // namespace animation_event_commands_menu

// ---- 이름 ----

void AnimationEventCommands::AddNameMenu(ui::MenuBuilder& menu, const Text& label, Text&& toolTip,
                                         bool canPick, NamePicked&& picked) noexcept {
    using namespace animation_event_commands_menu;
    auto kept = SharedPtr<NamePicked>::TryMake(allocator_, Move(picked));
    if (!kept) {
        WarnNotShown(kept.Error());
        return;
    }

    menu.AddSubMenu(label,
                    ui::MenuFill::CreateLambda([weak = WeakFromThis(), kept = kept.Value()](
                                                   ui::MenuBuilder& names) noexcept {
                        const SharedPtr<AnimationEventCommands> self = weak.Lock();
                        return self ? self->FillNames(names, kept) : Result<void>::Success();
                    }),
                    {.canExecute = Allows(canPick), .toolTip = Move(toolTip)});
}

Result<void> AnimationEventCommands::FillNames(ui::MenuBuilder& menu,
                                               const SharedPtr<NamePicked>& picked) noexcept {
    if (!Refresh() || workspace_.editing->Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const AnimationEventEditing& editing = *workspace_.editing;
    Array<Name> own(allocator_);
    Array<String> names(allocator_);
    Result<void> done = Result<void>::Success();
    for (const ClipEvent& event : editing.Draft().Events()) {
        done = done ? own.TryPushBack(event.name) : Move(done);
    }

    done = done ? AddAnimationNames(*editing.Names(), own.View(), names) : Move(done);
    done = done ? CollectAnimationNames(*workspace_.packages, editing.Skeleton(),
                                        AnimationNameKind::Notify, names)
                : Move(done);
    auto picker = SharedPtr<AnimationNamePicker>::TryMake(allocator_, allocator_, workspace_.shaper,
                                                          workspace_.platform);
    if (!done || !picker) {
        return Result<void>::Failure(!done ? done.Error() : picker.Error());
    }

    const WeakPtr<AnimationEventCommands> weak = WeakFromThis();
    done = picker.Value()->Initialize(
        Move(names),
        {.verify = Delegate<Text(StringView)>::CreateLambda([weak](StringView name) noexcept {
             const SharedPtr<AnimationEventCommands> self = weak.Lock();
             return self ? self->NameProblem(name) : Text();
         }),
         .picked =
             Delegate<void(StringView)>::CreateLambda([weak, picked](StringView name) noexcept {
                 // 닫으면 이 함수를 가진 목록을 메뉴가 놓는다. 목록은 부르는 동안 스스로 산다.
                 const SharedPtr<AnimationEventCommands> self = weak.Lock();
                 const SharedPtr<NamePicked> kept = picked;
                 if (self && self->workspace_.IsReady()) {
                     self->workspace_.timeline->TrackArea().Menu()->Close();
                     kept->ExecuteIfBound(name);
                 }
             })});
    if (done) {
        menu.AddWidget(Text(), SharedPtr<ui::Element>(picker.Value()));
    }

    return done;
}

// ---- 빈 곳 ----

void AnimationEventCommands::FillAddMenu(ui::MenuBuilder& menu, const Optional<uint32>& track,
                                         double time) noexcept {
    using namespace animation_event_commands_menu;
    if (!Refresh()) {
        return;
    }

    menu.BeginSection(Text(EventHeading));
    for (const bool isRanged : {false, true}) {
        // 꺼졌으면 설명 대신 까닭이다.
        Text problem = AddProblem();
        const bool canAdd = problem.IsEmpty();
        AddNameMenu(menu, Text(isRanged ? AddRangedText : AddText),
                    canAdd ? Text(isRanged ? AddRangedToolTip : AddToolTip) : Move(problem), canAdd,
                    NamePicked::CreateLambda(
                        [weak = WeakFromThis(), track, time, isRanged](StringView name) noexcept {
                            if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                                self->Add(name, track, time, isRanged);
                            }
                        }));
    }
}

void AnimationEventCommands::AddPasteAtOriginalTime(ui::MenuBuilder& menu,
                                                    const Optional<uint32>& track) noexcept {
    using namespace animation_event_commands_menu;
    menu.AddEntry(
        Text(PasteOriginalText),
        {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis(), track]() noexcept {
             if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                 self->Paste({.track = track, .time = {}});
             }
         }),
         .canExecute = Allows(CanPaste()),
         .toolTip = Text(PasteOriginalToolTip)});
}

// ---- 고른 이벤트 ----

void AnimationEventCommands::FillEventMenu(ui::MenuBuilder& menu) noexcept {
    using namespace animation_event_commands_menu;
    targets_.Clear();
    for (const uint32 index : ReadSelected()) {
        if (auto added = targets_.TryPushBack(workspace_.editing->EventNumber(index)); !added) {
            WarnNotShown(added.Error());
            targets_.Clear();
            return;
        }
    }

    menu.BeginSection(Text(EventHeading));
    if (targets_.IsEmpty() || !CanEdit()) {
        return;
    }

    if (targets_.Size() == 1) {
        const Optional<uint32> index = workspace_.editing->FindEvent(targets_[0]);
        if (index) {
            AddTimes(menu, targets_[0], workspace_.editing->Draft().Events()[*index]);
        }
    }

    AddWeight(menu);
    if (workspace_.editing->UsesLinks()) {
        AddImmediate(menu);
    }

    AddNameMenu(menu, Text(ReplaceText), Text(ReplaceToolTip), true,
                NamePicked::CreateLambda([weak = WeakFromThis()](StringView name) noexcept {
                    if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                        self->Rename(self->targets_.View(), name);
                    }
                }));
}

void AnimationEventCommands::AddTimes(ui::MenuBuilder& menu, uint32 number,
                                      const ClipEvent& event) noexcept {
    using namespace animation_event_commands_menu;
    const double length = workspace_.editing->Length();
    const double frame = FrameLength();
    const double time = static_cast<double>(event.time);
    const double duration = static_cast<double>(event.duration);
    // 문제가 있는 에셋이면 지금 값이 한도 밖일 수 있다. 보인 값이 잘려도 치지 않으면 쓰지 않는다.
    const double lastTime = math::Max(length - duration, 0.0);
    AddTimeField(menu, Text(TimeText), number, time, 0.0, lastTime, false,
                 &AnimationEventCommands::SetTime);
    AddTimeField(menu, Text(FrameText), number, time, 0.0, lastTime, true,
                 &AnimationEventCommands::SetTime);
    if (duration > 0.0) {
        const double shortest = math::Min(frame, duration);
        const double longest = math::Max(length - time, frame);
        AddTimeField(menu, Text(DurationText), number, duration, shortest, longest, false,
                     &AnimationEventCommands::SetDuration);
        AddTimeField(menu, Text(DurationFramesText), number, duration, shortest, longest, true,
                     &AnimationEventCommands::SetDuration);
    }
}

void AnimationEventCommands::AddTimeField(
    ui::MenuBuilder& menu, const Text& label, uint32 number, double seconds, double first,
    double last, bool isFrame,
    void (AnimationEventCommands::*set)(Span<const uint32>, double) noexcept) noexcept {
    using namespace animation_event_commands_menu;
    const double rate = workspace_.editing->TimelineRate().AsDecimal();
    const double unit = isFrame ? rate : 1.0;
    // 마지막 프레임은 반올림한다. 60fps의 끝이 59.9999로 구해질 수 있다.
    auto added = AddAnimationTimelineMenuNumber(
        menu, workspace_.timeline, workspace_.shaper, workspace_.platform, allocator_,
        {.label = label.Clone(),
         .value = Optional<double>(seconds * unit),
         .minimum = isFrame ? math::Round(first * rate) : first,
         .maximum = isFrame ? math::Round(last * rate) : last,
         .digits = isFrame ? 0 : TimeDigits,
         .onTyped = Delegate<void(double)>::CreateLambda(
             [weak = WeakFromThis(), set, number, unit](double typed) noexcept {
                 if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                     (self.Get()->*set)(Span<const uint32>(&number, 1), typed / unit);
                 }
             })});
    if (!added) {
        WarnNotShown(added.Error());
    }
}

void AnimationEventCommands::AddWeight(ui::MenuBuilder& menu) noexcept {
    using namespace animation_event_commands_menu;
    Optional<double> shown;
    bool isMixed = false;
    for (const uint32 number : targets_) {
        const Optional<uint32> index = workspace_.editing->FindEvent(number);
        if (!index) {
            continue;
        }

        const double weight = static_cast<double>(
            workspace_.editing->Draft().Events()[*index].triggerWeightThreshold);
        isMixed = isMixed || (shown && *shown != weight);
        shown = weight;
    }

    auto added = AddAnimationTimelineMenuNumber(
        menu, workspace_.timeline, workspace_.shaper, workspace_.platform, allocator_,
        {.label = Text(WeightText),
         .value = isMixed ? Optional<double>() : shown,
         .minimum = 0.0,
         .maximum = 1.0,
         .digits = WeightDigits,
         .onTyped =
             Delegate<void(double)>::CreateLambda([weak = WeakFromThis()](double typed) noexcept {
                 if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                     self->SetWeightThreshold(self->targets_.View(), typed);
                 }
             })});
    if (!added) {
        WarnNotShown(added.Error());
    }
}

void AnimationEventCommands::AddImmediate(ui::MenuBuilder& menu) noexcept {
    using namespace animation_event_commands_menu;
    bool allAre = true;
    for (const uint32 number : targets_) {
        const Optional<uint32> index = workspace_.editing->FindEvent(number);
        allAre = allAre && index && workspace_.editing->Draft().Events()[*index].immediate;
    }

    menu.AddEntry(
        Text(ImmediateText),
        {.execute = Delegate<void()>::CreateLambda([weak = WeakFromThis(), allAre]() noexcept {
             if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                 self->SetImmediate(self->targets_.View(), !allAre);
             }
         }),
         .isChecked = Allows(allAre),
         .check = ui::MenuCheckKind::Check,
         .toolTip = Text(ImmediateToolTip)});
}

// ---- 트랙 ----

void AnimationEventCommands::FillTrackMenu(ui::MenuBuilder& menu,
                                           const Optional<uint32>& track) noexcept {
    using namespace animation_event_commands_menu;
    if (!Refresh()) {
        return;
    }

    const usize count = workspace_.editing->Draft().Tracks().Size();
    const bool canEdit = CanEdit();
    const bool isFull = count >= AnimationEventDraft::MaxTracks;
    const WeakPtr<AnimationEventCommands> weak = WeakFromThis();
    menu.BeginSection(Text(TrackHeading));
    menu.AddEntry(Text(track ? InsertTrackText : AddTrackText),
                  {.execute = Delegate<void()>::CreateLambda([weak, track]() noexcept {
                       if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                           self->InsertTrack(track);
                       }
                   }),
                   .canExecute = Allows(canEdit && !isFull),
                   .toolTip = isFull  ? Text(TracksFullText)
                              : track ? Text(InsertTrackToolTip)
                                      : Text()});
    if (!track) {
        return;
    }

    const uint32 number = *track;
    menu.AddEntry(Text(RenameTrackText),
                  {.execute = Delegate<void()>::CreateLambda([weak, number]() noexcept {
                       const SharedPtr<AnimationEventCommands> self = weak.Lock();
                       if (self && self->workspace_.IsReady()) {
                           self->workspace_.timeline->RenameRow(
                               ToTrackItemId(AnimationTimelineItemKind::EventTrack, number));
                       }
                   }),
                   .canExecute = Allows(canEdit)});
    menu.AddEntry(Text(RemoveTrackText),
                  {.execute = Delegate<void()>::CreateLambda([weak, number]() noexcept {
                       if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                           self->RemoveTrack(number);
                       }
                   }),
                   .canExecute = Allows(canEdit && count > 1),
                   .toolTip = Text(count > 1 ? RemoveTrackToolTip : LastTrackText)});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
