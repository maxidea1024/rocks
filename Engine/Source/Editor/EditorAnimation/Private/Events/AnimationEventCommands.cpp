#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationEventCommands.h"

#include "../EditorAnimationLog.h"
#include "../Timeline/AnimationTimelineItem.h"
#include "../Timeline/AnimationTimelineReveal.h"
#include "../Timeline/AnimationTimelineView.h"
#include "AnimationEventDuration.h"
#include "AnimationEventEditing.h"
#include "AnimationEventShownTrack.h"
#include "AnimationEventText.h"
#include "AnimationEventTracks.h"

#include <Animation/ClipSource.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <ToolElements/Time/TimeScale.h>
#include <ToolElements/Time/TrackLaneView.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 메뉴의 내용은 AnimationEventCommandsMenu.cpp에 있다.
namespace rocks::editor {

namespace animation_event_commands {

constexpr StringView AddTitle = "Add Event";
constexpr StringView DeleteTitle = "Delete Event";
constexpr StringView DeleteManyTitle = "Delete Events";
constexpr StringView CutTitle = "Cut Event";
constexpr StringView CutManyTitle = "Cut Events";
constexpr StringView PasteTitle = "Paste Event";
constexpr StringView PasteManyTitle = "Paste Events";
constexpr StringView DuplicateTitle = "Duplicate Event";
constexpr StringView DuplicateManyTitle = "Duplicate Events";
constexpr StringView RenameTitle = "Rename Event";
constexpr StringView RenameManyTitle = "Rename Events";
constexpr StringView WeightTitle = "Set Minimum Trigger Weight";
constexpr StringView ImmediateTitle = "Make Event Immediate";
constexpr StringView ImmediateManyTitle = "Make Events Immediate";
constexpr StringView NotImmediateTitle = "Make Event Not Immediate";
constexpr StringView NotImmediateManyTitle = "Make Events Not Immediate";
constexpr StringView MoveTitle = "Move Event";
constexpr StringView MoveManyTitle = "Move Events";
constexpr StringView DurationTitle = "Set Event Duration";
constexpr StringView DurationManyTitle = "Set Event Durations";
constexpr StringView TypeTitle = "Set Event Type";
constexpr StringView TypeManyTitle = "Set Event Types";
constexpr StringView InsertTrackTitle = "Insert Event Track";
constexpr StringView AddTrackTitle = "Add Event Track";
constexpr StringView RemoveTrackTitle = "Remove Event Track";

constexpr TextLiteral CannotEditText =
    Loc("AnimationEvents.Problem.CannotEdit", "The asset cannot be edited now.");
constexpr TextLiteral NoNameText =
    Loc("AnimationEvents.Problem.NoName", "Enter a name for the event.");
constexpr TextLiteral BadNameText =
    Loc("AnimationEvents.Problem.BadName", "This name cannot be used.");
constexpr TextLiteral CopyFailedText =
    Loc("AnimationEvents.Edit.CopyFailed", "The events could not be copied.");
constexpr TextLiteral SettingsFailedText =
    Loc("AnimationEvents.Edit.SettingsNotCopied",
        "The events could not be copied because the settings of an event cannot be written as "
        "text.");
constexpr TextLiteral ClipboardFailedText =
    Loc("AnimationEvents.Edit.ClipboardFailed", "The clipboard could not be read.");
constexpr TextLiteral OtherVersionText =
    Loc("AnimationEvents.Edit.PasteVersion",
        "The events were copied with another version of the editor.");
constexpr TextLiteral DamagedText =
    Loc("AnimationEvents.Edit.PasteDamaged", "The copied events cannot be read.");
constexpr TextLiteral TooManyTracksText =
    Loc("AnimationEvents.Edit.TooManyTracks", "The asset cannot have that many event tracks.");
constexpr TextLiteral NotImmediateText =
    Loc("AnimationEvents.Edit.ImmediateCleared",
        "Animations have no immediate events. The pasted events are normal events.");

// 복사한 이벤트의 트랙과 시간의 폭이다.
struct Extent {
    int64 firstTrack = NumericLimits<int64>::Max();
    int64 lastTrack = 0;
    double start = NumericLimits<double>::Max();
    double end = 0.0;
};

Extent ExtentOf(Span<const ClipEvent> events) noexcept {
    Extent extent;
    for (const ClipEvent& event : events) {
        // 손으로 고친 글이면 음수일 수 있다.
        const int64 track = math::Max(static_cast<int64>(event.track), int64{0});
        const double start = static_cast<double>(event.time);
        extent.firstTrack = math::Min(extent.firstTrack, track);
        extent.lastTrack = math::Max(extent.lastTrack, track);
        extent.start = math::Min(extent.start, start);
        extent.end = math::Max(extent.end, start + static_cast<double>(event.duration));
    }

    return extent;
}

ui::TrackItemId ItemOf(uint32 number) noexcept {
    return ToTrackItemId(AnimationTimelineItemKind::Event, number);
}

// 비유한 값이 있는 이벤트는 초안이 옮기거나 늘일 수 없다. 그 칸만 새 값으로 바꾼다.
Result<void> Overwrite(AnimationEventDraft& draft, uint32 index, float ClipEvent::* field,
                       double value, Allocator& allocator) noexcept {
    auto copy = CloneClipEvent(draft.Events()[index], allocator);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    copy.Value().*field = static_cast<float>(value);
    return draft.SetEvent(index, copy.Value());
}

} // namespace animation_event_commands

AnimationEventCommands::AnimationEventCommands(Allocator& allocator) noexcept
    : allocator_(allocator), targets_(allocator) {
}

AnimationEventCommands::~AnimationEventCommands() noexcept {
    Release();
}

Result<void> AnimationEventCommands::Start(AnimationEventWorkspace&& workspace) noexcept {
    if (!workspace.IsReady()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (workspace_.IsReady()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    workspace_ = Move(workspace);
    workspace_.tracks->SetRowMenu(AnimationEventRowMenu::CreateLambda(
        [weak = WeakFromThis()](const Optional<uint32>& track, ui::MenuBuilder& menu) noexcept {
            if (const SharedPtr<AnimationEventCommands> self = weak.Lock()) {
                self->FillTrackMenu(menu, track);
            }

            return Result<void>::Success();
        }));
    return Result<void>::Success();
}

void AnimationEventCommands::Release() noexcept {
    if (workspace_.tracks != nullptr) {
        workspace_.tracks->SetRowMenu({});
    }

    // 알림 안에서 창을 닫을 수 있다. 실행 중인 것은 비울 수만 있다.
    workspace_.onNotice.Unbind();
    workspace_.timeline.Reset();
    workspace_.shaper.Reset();
    workspace_.editing = nullptr;
    workspace_.tracks = nullptr;
    workspace_.rows = nullptr;
    workspace_.packages = nullptr;
    workspace_.platform = {};
}

// ---- 읽기 ----

bool AnimationEventCommands::Refresh() const noexcept {
    if (!workspace_.IsReady()) {
        return false;
    }

    // 다시 읽어야 번호가 지금 에셋의 자리를 가리킨다.
    (void)workspace_.editing->Revision();
    return true;
}

bool AnimationEventCommands::CanEdit() const noexcept {
    return Refresh() && workspace_.editing->CanEdit();
}

double AnimationEventCommands::FrameLength() const noexcept {
    return 1.0 / workspace_.editing->TimelineRate().AsDecimal();
}

AnimationEventLimits AnimationEventCommands::Limits() const noexcept {
    return {.length = workspace_.editing->Length(), .frame = FrameLength()};
}

Array<uint32> AnimationEventCommands::ReadSelected() const noexcept {
    Array<uint32> picked(allocator_);
    if (!Refresh()) {
        return picked;
    }

    Result<void> done = Result<void>::Success();
    workspace_.timeline->Lanes().ForEachSelected([&](ui::TrackItemId id) noexcept {
        const Optional<uint32> event = KindOfTrackItem(id) == AnimationTimelineItemKind::Event
                                           ? workspace_.editing->FindEvent(NumberOfTrackItem(id))
                                           : Optional<uint32>();
        done = done && event ? picked.TryPushBack(*event) : Move(done);
    });
    if (!done) {
        Log::Warning(LogEditorAnimation, "The selected events could not be read: {Error}",
                     ErrorCodeName(done.Error()));
        picked.Clear();
    }

    picked.Sort();
    return picked;
}

bool AnimationEventCommands::HasSelected() const noexcept {
    return !ReadSelected().IsEmpty();
}

void AnimationEventCommands::Notify(const Text& reason) const noexcept {
    workspace_.onNotice.ExecuteIfBound(reason);
}

void AnimationEventCommands::SelectEvents(Span<const uint32> numbers) noexcept {
    Array<ui::TrackItemId> items(allocator_);
    for (const uint32 number : numbers) {
        if (auto added = items.TryPushBack(animation_event_commands::ItemOf(number)); !added) {
            Log::Warning(LogEditorAnimation, "The new events could not be selected: {Error}",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    SelectAnimationTimelineItems(*workspace_.timeline, *workspace_.rows, items.View());
}

// ---- 되는 때 ----

bool AnimationEventCommands::CanRemove() const noexcept {
    return CanEdit() && HasSelected();
}

bool AnimationEventCommands::CanCopy() const noexcept {
    return workspace_.platform.writeClipboardText != nullptr && HasSelected();
}

bool AnimationEventCommands::CanCut() const noexcept {
    return CanEdit() && CanCopy();
}

bool AnimationEventCommands::CanDuplicate() const noexcept {
    return CanEdit() && HasSelected();
}

bool AnimationEventCommands::CanPaste() const noexcept {
    if (workspace_.platform.readClipboardText == nullptr || !AddProblem().IsEmpty()) {
        return false;
    }

    // 메뉴를 그릴 때마다 묻는 것이라 읽지 못해도 알리지 않는다.
    String text(allocator_);
    return workspace_.platform.readClipboardText(text).IsOk() && IsAnimationEventText(text.View());
}

Text AnimationEventCommands::AddProblem() const noexcept {
    using namespace animation_event_commands;
    if (!CanEdit()) {
        return Text(CannotEditText);
    }

    return workspace_.editing->Length() > 0.0 ? Text() : workspace_.editing->NoLengthText();
}

Text AnimationEventCommands::NameProblem(StringView name) const noexcept {
    using namespace animation_event_commands;
    NamePool* const names = workspace_.IsReady() ? workspace_.editing->Names() : nullptr;
    if (names == nullptr) {
        return Text(CannotEditText);
    }

    const auto interned = names->TryIntern(name);
    if (!interned) {
        return Text(BadNameText);
    }

    return interned.Value().IsNone() ? Text(NoNameText) : Text();
}

// ---- 지우기와 클립보드 ----

bool AnimationEventCommands::RemoveSelected(StringView title, StringView manyTitle) noexcept {
    const Array<uint32> picked = ReadSelected();
    if (picked.IsEmpty()) {
        return false;
    }

    return workspace_.editing
        ->Edit(picked.Size() > 1 ? manyTitle : title,
               AnimationEventEdit::CreateLambda([&picked](AnimationEventDraft& draft) noexcept {
                   return draft.RemoveEvents(picked.View());
               }))
        .IsOk();
}

void AnimationEventCommands::Remove() noexcept {
    using namespace animation_event_commands;
    (void)RemoveSelected(DeleteTitle, DeleteManyTitle);
}

bool AnimationEventCommands::Copy() noexcept {
    using namespace animation_event_commands;
    if (!CanCopy()) {
        return false;
    }

    const Array<uint32> picked = ReadSelected();
    const AnimationEventDraft& draft = workspace_.editing->Draft();
    AnimationCopiedEvents copied(allocator_);
    copied.source = workspace_.editing->Asset();
    Result<void> done = Result<void>::Success();
    for (const uint32 index : picked) {
        auto event = CloneClipEvent(draft.Events()[index], allocator_);
        if (!event) {
            done = Result<void>::Failure(event.Error());
            break;
        }

        // 없는 트랙의 이벤트는 보이던 줄의 것이다.
        event.Value().track = static_cast<int32>(*ShownAnimationEventTrack(draft, index));
        done = copied.events.TryPushBack(Move(event.Value()));
        if (!done) {
            break;
        }
    }

    StringBuilder<> text(allocator_);
    done = done ? WriteAnimationEventText(*workspace_.packages, copied, text) : Move(done);
    done = done ? workspace_.platform.writeClipboardText(text.View()) : Move(done);
    if (!done) {
        Log::Warning(LogEditorAnimation, "The selected events could not be copied: {Error}",
                     ErrorCodeName(done.Error()));
        Notify(Text(done.Error() == ErrorCode::Unsupported ? SettingsFailedText : CopyFailedText));
    }

    return done.IsOk();
}

void AnimationEventCommands::Cut() noexcept {
    using namespace animation_event_commands;
    // 되돌려 놓을 수 없는 것을 지우지 않는다.
    if (CanCut() && Copy()) {
        (void)RemoveSelected(CutTitle, CutManyTitle);
    }
}

void AnimationEventCommands::Duplicate() noexcept {
    using namespace animation_event_commands;
    if (!CanDuplicate()) {
        return;
    }

    const Array<uint32> picked = ReadSelected();
    const double frame = FrameLength();
    Array<uint32> numbers(allocator_);
    const auto duplicate = [&](AnimationEventDraft& draft) noexcept {
        double start = NumericLimits<double>::Max();
        double end = 0.0;
        for (const uint32 index : picked) {
            const ClipEvent& event = draft.Events()[index];
            const double time = static_cast<double>(event.time);
            start = math::Min(start, time);
            end = math::Max(end, time + static_cast<double>(event.duration));
        }

        const double offset = math::Max(end - start, frame);
        for (const uint32 index : picked) {
            auto copy = CloneClipEvent(draft.Events()[index], allocator_);
            if (!copy) {
                return Result<void>::Failure(copy.Error());
            }

            ClipEvent& event = copy.Value();
            event.time = static_cast<float>(static_cast<double>(event.time) + offset);
            event.track = static_cast<int32>(*ShownAnimationEventTrack(draft, index));
            const auto added = draft.AddEvent(event);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto kept = numbers.TryPushBack(
                    workspace_.editing->NewEventNumber(draft.EventId(added.Value())));
                !kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    };
    const auto done = workspace_.editing->Edit(
        picked.Size() > 1 ? DuplicateManyTitle : DuplicateTitle,
        AnimationEventEdit::CreateLambda(
            [&duplicate](AnimationEventDraft& draft) noexcept { return duplicate(draft); }));
    if (done && workspace_.IsReady()) {
        SelectEvents(numbers.View());
    }
}

// ---- 붙이기 ----

bool AnimationEventCommands::ReadClipboard(AnimationCopiedEvents& out) noexcept {
    using namespace animation_event_commands;
    String text(allocator_);
    if (auto read = workspace_.platform.readClipboardText(text); !read) {
        Log::Warning(LogEditorAnimation, "The clipboard could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        Notify(Text(ClipboardFailedText));
        return false;
    }

    if (auto read = ReadAnimationEventText(*workspace_.packages, text.View(), out); !read) {
        Log::Warning(LogEditorAnimation, "The copied events could not be read: {Error}",
                     ErrorCodeName(read.Error()));
        Notify(Text(read.Error() == ErrorCode::Unsupported ? OtherVersionText : DamagedText));
        return false;
    }

    return true;
}

bool AnimationEventCommands::FitToAsset(AnimationCopiedEvents& copied) const noexcept {
    const bool usesLinks = workspace_.editing->UsesLinks();
    const bool keepsLinks =
        usesLinks && !copied.source.IsNull() && copied.source == workspace_.editing->Asset();
    bool cleared = false;
    for (ClipEvent& event : copied.events) {
        if (!keepsLinks) {
            // 슬롯만 비우면 첫 줄의 세그먼트를 따라 움직인다.
            event.linkSlot = Name{};
            event.linkMethod = AnimationLinkMethod::Absolute;
        }

        if (!usesLinks && event.immediate) {
            event.immediate = false;
            cleared = true;
        }
    }

    return cleared;
}

void AnimationEventCommands::Paste(const AnimationEventPasteSpot& spot) noexcept {
    using namespace animation_event_commands;
    AnimationCopiedEvents copied(allocator_);
    if (!CanPaste() || !ReadClipboard(copied) || !Refresh()) {
        return;
    }

    AnimationEventEditing& editing = *workspace_.editing;
    const Optional<uint32> target =
        spot.track ? editing.FindTrack(*spot.track) : Optional<uint32>(0u);
    if (!target) {
        // 메뉴를 연 뒤에 트랙이 없어졌다.
        return;
    }

    const Extent extent = ExtentOf(copied.events.View());
    const int64 rise = static_cast<int64>(*target) - extent.firstTrack;
    const int64 needed = extent.lastTrack + rise + 1;
    if (needed > static_cast<int64>(AnimationEventDraft::MaxTracks)) {
        Notify(Text(TooManyTracksText));
        return;
    }

    const bool cleared = FitToAsset(copied);
    const double offset =
        spot.time ? NewTime(*spot.time, extent.end > extent.start) - extent.start : 0.0;
    Array<uint32> numbers(allocator_);
    const auto paste = [&](AnimationEventDraft& draft) noexcept {
        while (static_cast<int64>(draft.Tracks().Size()) < needed) {
            const auto name = draft.NewTrackName(*editing.Names());
            const auto added =
                name ? draft.AddTrack(name.Value()) : Result<uint32>::Failure(name.Error());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (ClipEvent& event : copied.events) {
            event.track =
                static_cast<int32>(math::Max(static_cast<int64>(event.track), int64{0}) + rise);
            event.time =
                static_cast<float>(math::Max(static_cast<double>(event.time) + offset, 0.0));
            const auto added = draft.AddEvent(event);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto kept =
                    numbers.TryPushBack(editing.NewEventNumber(draft.EventId(added.Value())));
                !kept) {
                return kept;
            }
        }

        return Result<void>::Success();
    };
    const auto done =
        editing.Edit(copied.events.Size() > 1 ? PasteManyTitle : PasteTitle,
                     AnimationEventEdit::CreateLambda(
                         [&paste](AnimationEventDraft& draft) noexcept { return paste(draft); }));
    if (!done || !workspace_.IsReady()) {
        return;
    }

    SelectEvents(numbers.View());
    if (cleared) {
        // 알림이 창을 닫을 수 있어 마지막이다.
        Notify(Text(NotImmediateText));
    }
}

// ---- 새 이벤트 ----

double AnimationEventCommands::NewTime(double time, bool isRanged) const noexcept {
    const double length = workspace_.editing->Length();
    const double last = math::Max(isRanged ? length - FrameLength() : length, 0.0);
    return math::Clamp(workspace_.timeline->Scale().Snap(time), 0.0, last);
}

void AnimationEventCommands::Add(StringView name, const Optional<uint32>& track, double time,
                                 bool isRanged) noexcept {
    // 이름을 고르는 동안 에셋이 바뀌었을 수 있다.
    Text problem = NameProblem(name);
    problem = problem.IsEmpty() ? AddProblem() : Move(problem);
    if (!problem.IsEmpty()) {
        Notify(problem);
        return;
    }

    AnimationEventEditing& editing = *workspace_.editing;
    const auto interned = editing.Names()->TryIntern(name);
    const Optional<uint32> target = track ? editing.FindTrack(*track) : Optional<uint32>(0u);
    if (!interned || !target) {
        return;
    }

    ClipEvent event;
    event.name = interned.Value();
    event.track = static_cast<int32>(*target);
    event.time = static_cast<float>(NewTime(time, isRanged));
    event.duration =
        isRanged ? static_cast<float>(math::Min(FrameLength(), editing.Length())) : 0.0f;
    uint32 number = 0;
    const auto done =
        editing.Edit(animation_event_commands::AddTitle,
                     AnimationEventEdit::CreateLambda([&](AnimationEventDraft& draft) noexcept {
                         const auto added = draft.AddEvent(event);
                         if (!added) {
                             return Result<void>::Failure(added.Error());
                         }

                         number = editing.NewEventNumber(draft.EventId(added.Value()));
                         return Result<void>::Success();
                     }));
    if (done && workspace_.IsReady()) {
        SelectEvents(Span<const uint32>(&number, 1));
    }
}

// ---- 값 고치기 ----

void AnimationEventCommands::Change(StringView title, StringView manyTitle,
                                    Span<const uint32> numbers,
                                    const EventChange& change) noexcept {
    if (!Refresh()) {
        return;
    }

    AnimationEventEditing& editing = *workspace_.editing;
    (void)editing.Edit(numbers.Size() > 1 ? manyTitle : title,
                       AnimationEventEdit::CreateLambda([&](AnimationEventDraft& draft) noexcept {
                           for (const uint32 number : numbers) {
                               const Optional<uint32> index = editing.FindEvent(number);
                               if (!index) {
                                   continue;
                               }

                               auto value = CloneClipEvent(draft.Events()[*index], allocator_);
                               if (!value) {
                                   return Result<void>::Failure(value.Error());
                               }

                               change.Execute(value.Value());
                               if (auto set = draft.SetEvent(*index, value.Value()); !set) {
                                   return set;
                               }
                           }

                           return Result<void>::Success();
                       }));
}

void AnimationEventCommands::Rename(Span<const uint32> numbers, StringView name) noexcept {
    using namespace animation_event_commands;
    if (const Text problem = NameProblem(name); !problem.IsEmpty()) {
        Notify(problem);
        return;
    }

    const auto interned = workspace_.editing->Names()->TryIntern(name);
    if (interned) {
        Change(RenameTitle, RenameManyTitle, numbers,
               EventChange::CreateLambda([wanted = interned.Value()](ClipEvent& event) noexcept {
                   event.name = wanted;
               }));
    }
}

void AnimationEventCommands::SetWeightThreshold(Span<const uint32> numbers,
                                                double threshold) noexcept {
    using namespace animation_event_commands;
    Change(WeightTitle, WeightTitle, numbers,
           EventChange::CreateLambda([threshold](ClipEvent& event) noexcept {
               event.triggerWeightThreshold = static_cast<float>(threshold);
           }));
}

void AnimationEventCommands::SetImmediate(Span<const uint32> numbers, bool isImmediate) noexcept {
    using namespace animation_event_commands;
    Change(isImmediate ? ImmediateTitle : NotImmediateTitle,
           isImmediate ? ImmediateManyTitle : NotImmediateManyTitle, numbers,
           EventChange::CreateLambda(
               [isImmediate](ClipEvent& event) noexcept { event.immediate = isImmediate; }));
}

void AnimationEventCommands::SetType(Span<const uint32> numbers, StringView type) noexcept {
    using namespace animation_event_commands;
    NamePool* const names = workspace_.IsReady() ? workspace_.editing->Names() : nullptr;
    if (names == nullptr) {
        return;
    }

    const auto interned = names->TryIntern(type);
    if (!interned) {
        Notify(Text(BadNameText));
        return;
    }

    Change(TypeTitle, TypeManyTitle, numbers,
           EventChange::CreateLambda(
               [wanted = interned.Value()](ClipEvent& event) noexcept { event.type = wanted; }));
}

void AnimationEventCommands::SetTime(Span<const uint32> numbers, double seconds) noexcept {
    using namespace animation_event_commands;
    if (!Refresh()) {
        return;
    }

    const AnimationEventEditing& editing = *workspace_.editing;
    const double length = editing.Length();
    (void)workspace_.editing->Edit(
        numbers.Size() > 1 ? MoveManyTitle : MoveTitle,
        AnimationEventEdit::CreateLambda([&](AnimationEventDraft& draft) noexcept {
            for (const uint32 number : numbers) {
                const Optional<uint32> index = editing.FindEvent(number);
                const Optional<uint32> track =
                    index ? ShownAnimationEventTrack(draft, *index) : Optional<uint32>();
                if (!track) {
                    continue;
                }

                const ClipEvent& event = draft.Events()[*index];
                if (!math::IsFinite(event.time)) {
                    if (auto set = Overwrite(draft, *index, &ClipEvent::time,
                                             math::Clamp(seconds, 0.0, length), allocator_);
                        !set) {
                        return set;
                    }

                    continue;
                }

                // 하나씩 옮겨야 모두 같은 시간에 온다.
                const AnimationEventMove move{.event = *index, .track = static_cast<int32>(*track)};
                const double offset = seconds - static_cast<double>(event.time);
                if (auto moved =
                        draft.MoveEvents(Span<const AnimationEventMove>(&move, 1), offset, length);
                    !moved) {
                    return moved;
                }
            }

            return Result<void>::Success();
        }));
}

void AnimationEventCommands::SetDuration(Span<const uint32> numbers, double seconds) noexcept {
    using namespace animation_event_commands;
    if (!Refresh()) {
        return;
    }

    const AnimationEventEditing& editing = *workspace_.editing;
    const AnimationEventLimits limits = Limits();
    (void)workspace_.editing->Edit(
        numbers.Size() > 1 ? DurationManyTitle : DurationTitle,
        AnimationEventEdit::CreateLambda([&](AnimationEventDraft& draft) noexcept {
            for (const uint32 number : numbers) {
                const Optional<uint32> index = editing.FindEvent(number);
                if (!index || !HasAnimationEventDuration(draft.Events()[*index])) {
                    continue;
                }

                const ClipEvent& event = draft.Events()[*index];
                const bool isSound = math::IsFinite(event.time) && math::IsFinite(event.duration);
                const double start = math::IsFinite(event.time) ? event.time : 0.0;
                const double longest = math::Max(limits.length - start, limits.frame);
                auto set = isSound
                               ? draft.SetDuration(*index, seconds, limits)
                               : Overwrite(draft, *index, &ClipEvent::duration,
                                           math::Clamp(seconds, limits.frame, longest), allocator_);
                if (!set) {
                    return set;
                }
            }

            return Result<void>::Success();
        }));
}

// ---- 트랙 ----

void AnimationEventCommands::InsertTrack(const Optional<uint32>& before) noexcept {
    using namespace animation_event_commands;
    if (!CanEdit()) {
        return;
    }

    AnimationEventEditing& editing = *workspace_.editing;
    const Optional<uint32> at =
        before ? editing.FindTrack(*before)
               : Optional<uint32>(static_cast<uint32>(editing.Draft().Tracks().Size()));
    if (!at) {
        return;
    }

    uint32 number = 0;
    const auto done =
        editing.Edit(before ? InsertTrackTitle : AddTrackTitle,
                     AnimationEventEdit::CreateLambda([&](AnimationEventDraft& draft) noexcept {
                         const auto name = draft.NewTrackName(*editing.Names());
                         auto inserted = name ? draft.InsertTrack(*at, name.Value())
                                              : Result<void>::Failure(name.Error());
                         number = editing.NewTrackNumber(draft.TrackId(*at));
                         return inserted;
                     }));
    if (done && workspace_.IsReady()) {
        workspace_.timeline->RenameRow(
            ToTrackItemId(AnimationTimelineItemKind::EventTrack, number));
    }
}

void AnimationEventCommands::RemoveTrack(uint32 number) noexcept {
    const Optional<uint32> track =
        CanEdit() ? workspace_.editing->FindTrack(number) : Optional<uint32>();
    if (track && workspace_.editing->Draft().Tracks().Size() > 1) {
        (void)workspace_.editing->Edit(
            animation_event_commands::RemoveTrackTitle,
            AnimationEventEdit::CreateLambda([index = *track](AnimationEventDraft& draft) noexcept {
                return draft.RemoveTrack(index);
            }));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
