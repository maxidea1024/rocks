#include "AnimationCompositionEventEditing.h"

#include "AnimationCompositionEdits.h"
#include "AnimationCompositionIssueTexts.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_composition_event_editing {

constexpr TextLiteral NoLengthText = Loc("AnimationCompositionEditor.Events.NoLength",
                                         "Add an animation to a slot before you add an event.");

} // namespace animation_composition_event_editing

uint64 AnimationCompositionEventEditing::Revision() noexcept {
    return edits_.Revision();
}

bool AnimationCompositionEventEditing::CanEdit() const noexcept {
    return edits_.CanEdit();
}

bool AnimationCompositionEventEditing::IsEditing() const noexcept {
    return edits_.IsEditing();
}

Allocator& AnimationCompositionEventEditing::GetAllocator() const noexcept {
    return edits_.GetAllocator();
}

NamePool* AnimationCompositionEventEditing::Names() const noexcept {
    return edits_.Names();
}

AssetId AnimationCompositionEventEditing::Asset() const noexcept {
    return edits_.Asset();
}

ObjectHandle AnimationCompositionEventEditing::Skeleton() const noexcept {
    return edits_.Skeleton();
}

bool AnimationCompositionEventEditing::UsesLinks() const noexcept {
    return true;
}

Result<void> AnimationCompositionEventEditing::ReadLinkSlots(Array<Name>& out) const noexcept {
    const AnimationCompositionDraft& draft = edits_.Draft();
    for (uint32 track = 0; track < draft.TrackCount(); ++track) {
        if (auto added = out.TryPushBack(draft.TrackSlot(track)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// ---- 읽기 ----

const AnimationEventDraft& AnimationCompositionEventEditing::Draft() const noexcept {
    return edits_.Draft().Events();
}

const AnimationEventDraft& AnimationCompositionEventEditing::Stored() const noexcept {
    return edits_.Stored().Events();
}

Interval<double> AnimationCompositionEventEditing::ShownTime(uint32 event) const noexcept {
    // 세그먼트의 앞 끝을 자르는 동안에는 놓을 때까지 처음 시간을 보인다.
    const Optional<uint32> at = edits_.ShownTimes() == AnimationCompositionShownTimes::Stored
                                    ? edits_.FindStoredEvent(edits_.EventNumber(event))
                                    : Optional<uint32>(event);
    const Span<const ClipEvent> events = edits_.TimeDraft().Events().Events();
    if (!at || *at >= events.Size()) {
        return {0.0, 0.0};
    }

    const double start = static_cast<double>(events[*at].time);
    return {start, start + static_cast<double>(events[*at].duration)};
}

double AnimationCompositionEventEditing::Length() const noexcept {
    return edits_.Draft().Length();
}

FrameRate AnimationCompositionEventEditing::TimelineRate() const noexcept {
    return edits_.TimelineRate();
}

Text AnimationCompositionEventEditing::NameText(Name name) const noexcept {
    return edits_.NameText(name);
}

Text AnimationCompositionEventEditing::NoLengthText() const noexcept {
    return Text(animation_composition_event_editing::NoLengthText);
}

Text AnimationCompositionEventEditing::IssueText(uint32 event) const noexcept {
    const AnimationCompositionDiagnostic* const issue = edits_.FindEventIssue(event);
    return issue != nullptr ? AnimationCompositionIssueText(*issue) : Text();
}

// ---- 번호 ----

uint32 AnimationCompositionEventEditing::EventNumber(uint32 event) const noexcept {
    return edits_.EventNumber(event);
}

uint32 AnimationCompositionEventEditing::TrackNumber(uint32 track) const noexcept {
    return edits_.EventTrackNumber(track);
}

Optional<uint32> AnimationCompositionEventEditing::FindEvent(uint32 number) const noexcept {
    return edits_.FindEvent(number);
}

Optional<uint32> AnimationCompositionEventEditing::FindTrack(uint32 number) const noexcept {
    return edits_.FindEventTrack(number);
}

Optional<uint32> AnimationCompositionEventEditing::FindStoredEvent(uint32 number) const noexcept {
    return edits_.FindStoredEvent(number);
}

uint32 AnimationCompositionEventEditing::NewEventNumber(uint32 id) const noexcept {
    return edits_.Numbers().EventNumber(id);
}

uint32 AnimationCompositionEventEditing::NewTrackNumber(uint32 id) const noexcept {
    return edits_.Numbers().EventTrackNumber(id);
}

// ---- 편집 ----

Result<void> AnimationCompositionEventEditing::Edit(StringView title,
                                                    const AnimationEventEdit& edit) noexcept {
    return edits_.Edit(title, AnimationCompositionDraftEdit::CreateLambda(
                                  [&edit](AnimationCompositionDraft& draft) noexcept {
                                      return edit.Execute(draft.Events());
                                  }));
}

Result<void> AnimationCompositionEventEditing::Preview(StringView title,
                                                       const AnimationEventEdit& edit) noexcept {
    if (!edit.IsBound()) {
        return edits_.Preview(title, {});
    }

    return edits_.Preview(title, AnimationCompositionDraftEdit::CreateLambda(
                                     [&edit](AnimationCompositionDraft& draft) noexcept {
                                         return edit.Execute(draft.Events());
                                     }));
}

} // namespace rocks::editor
