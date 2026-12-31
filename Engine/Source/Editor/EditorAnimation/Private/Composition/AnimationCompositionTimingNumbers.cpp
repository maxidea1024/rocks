#include "AnimationCompositionTimingNumbers.h"

#include "../EditorAnimationLog.h"
#include "AnimationCompositionEdits.h"

#include <AnimationRuntime/Composition/AnimationCompositionTimings.h>
#include <AnimationTools/AnimationCompositionDraft.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace animation_composition_timing_numbers {

using State = AnimationCompositionTimingState;

State StateOf(const Result<void>& read) noexcept {
    if (read) {
        return State::Ready;
    }

    switch (read.Error()) {
    case ErrorCode::NotReady:
        return State::NotReady;
    case ErrorCode::CapacityExceeded:
        return State::TooMany;
    default:
        return State::Failed;
    }
}

// items에서 item과 짝인 번호다.
Optional<uint32> FindTiming(const Array<uint32>& items, const Array<uint32>& timings,
                            uint32 item) noexcept {
    const usize at = items.Find(item);
    return at < timings.Size() && timings[at] != 0 ? Optional<uint32>(timings[at])
                                                   : Optional<uint32>();
}

} // namespace animation_composition_timing_numbers

AnimationCompositionTimingNumbers::AnimationCompositionTimingNumbers(
    AnimationCompositionEdits& edits) noexcept
    : edits_(edits), data_(edits.GetAllocator()), timings_(edits.GetAllocator()),
      clips_(edits.GetAllocator()), sections_(edits.GetAllocator()), events_(edits.GetAllocator()),
      sectionTimings_(edits.GetAllocator()), eventTimings_(edits.GetAllocator()) {
}

uint64 AnimationCompositionTimingNumbers::Revision() noexcept {
    const uint64 edited = edits_.Revision();
    if (read_ == Optional<uint64>(edited) || edits_.IsEditing()) {
        return revision_;
    }

    timings_.Clear();
    sectionTimings_.Clear();
    eventTimings_.Clear();
    const auto done = Read();
    const AnimationCompositionTimingState before = state_;
    state_ = animation_composition_timing_numbers::StateOf(done);
    if (state_ != AnimationCompositionTimingState::Ready) {
        // 일부만 센 번호를 보이지 않는다.
        timings_.Clear();
        sectionTimings_.Clear();
        eventTimings_.Clear();
    }

    if (state_ != AnimationCompositionTimingState::Failed) {
        read_ = edited;
        ++revision_;
        return revision_;
    }

    // 잠깐의 오류일 수 있으므로 다음에 다시 구한다. 거듭 실패하는 동안 화면을 다시 짓거나 로그를
    // 쌓지 않는다.
    read_ = {};
    if (before != state_) {
        ++revision_;
        Log::Warning(LogEditorAnimation, "The timing numbers could not be read: {Error}",
                     ErrorCodeName(done.Error()));
    }

    return revision_;
}

Result<void> AnimationCompositionTimingNumbers::Read() noexcept {
    Allocator& allocator = edits_.GetAllocator();
    // 다음 편집이 쓸 값으로 센다. 재생할 값과 같다.
    AnimationCompositionDraft draft(allocator);
    auto done = draft.CopyFrom(edits_.Stored());
    done = done ? draft.Finish() : Move(done);
    clips_.Clear();
    sections_.Clear();
    events_.Clear();
    Array<Array<ClipEvent>> clipEvents(allocator);
    for (const AnimationCompositionDraftClip& clip : draft.Clips()) {
        Array<ClipEvent> events(allocator);
        // 길이를 모르는 클립은 풀리지 않은 것이다. 아래에서 NotReady가 된다.
        done = done && clip.length > 0.0f ? edits_.ReadClipEvents(clip.asset, events) : Move(done);
        done = done ? clipEvents.TryPushBack(Move(events)) : Move(done);
        done = done ? clips_.TryPushBack(clip.asset) : Move(done);
    }

    // 위의 배열이 다 자란 뒤에 가리킨다.
    Array<AnimationCompositionTimingClip> clips(allocator);
    for (usize index = 0; done && index < clipEvents.Size(); ++index) {
        const AnimationCompositionDraftClip& clip = draft.Clips()[index];
        done = clips.TryPushBack({.length = static_cast<float>(clip.length),
                                  .rateScale = clip.rateScale,
                                  .events = clipEvents[index].View()});
    }

    for (uint32 index = 0; done && index < draft.Sections().Size(); ++index) {
        done = sections_.TryPushBack(edits_.Numbers().SectionNumber(draft.SectionId(index)));
    }

    for (uint32 index = 0; done && index < draft.Events().Events().Size(); ++index) {
        done = events_.TryPushBack(edits_.Numbers().EventNumber(draft.Events().EventId(index)));
    }

    if (!done) {
        return done;
    }

    AnimationCompositionTimingSource source;
    source.clips = clips.View();
    source.slotTracks = draft.SlotTracks();
    source.sections = draft.Sections();
    source.events = draft.Events().Events();
    done = ReadAnimationCompositionTimingData(source, data_);
    done = done ? OrderAnimationCompositionTimings(data_, timings_) : Move(done);
    return done ? NumberItems() : Move(done);
}

Result<void> AnimationCompositionTimingNumbers::NumberItems() noexcept {
    auto done = sectionTimings_.TryResize(sections_.Size());
    done = done ? eventTimings_.TryResize(events_.Size()) : Move(done);
    if (!done) {
        return done;
    }

    for (uint32 index = 0; index < timings_.Size(); ++index) {
        const AnimationCompositionTiming& timing = timings_[index];
        const bool isStart = timing.kind == AnimationCompositionTimingKind::Event ||
                             timing.kind == AnimationCompositionTimingKind::EventBegin;
        if (timing.kind == AnimationCompositionTimingKind::Section) {
            sectionTimings_[timing.section] = index + 1;
        } else if (isStart && timing.hit.clip == NoSharedAnimationClip) {
            eventTimings_[timing.hit.eventIndex] = index + 1;
        }
    }

    return Result<void>::Success();
}

const ClipEvent* AnimationCompositionTimingNumbers::EventOf(
    const AnimationCompositionTiming& timing) const noexcept {
    if (timing.kind == AnimationCompositionTimingKind::Section) {
        return nullptr;
    }

    const AnimationCompositionEventHit& hit = timing.hit;
    return hit.clip == NoSharedAnimationClip ? &data_.events[hit.eventIndex]
                                             : &data_.clips[hit.clip].data->events[hit.eventIndex];
}

AssetId
AnimationCompositionTimingNumbers::ClipOf(const AnimationCompositionTiming& timing) const noexcept {
    const bool isInClip = timing.kind != AnimationCompositionTimingKind::Section &&
                          timing.hit.clip != NoSharedAnimationClip;
    return isInClip ? clips_[timing.hit.clip] : AssetId{};
}

Name AnimationCompositionTimingNumbers::SlotOf(
    const AnimationCompositionTiming& timing) const noexcept {
    const bool isInClip = timing.kind != AnimationCompositionTimingKind::Section &&
                          timing.hit.clip != NoSharedAnimationClip;
    return isInClip ? data_.tracks[timing.hit.track].slot : Name{};
}

Name AnimationCompositionTimingNumbers::SectionNameOf(
    const AnimationCompositionTiming& timing) const noexcept {
    return timing.kind == AnimationCompositionTimingKind::Section
               ? data_.sections[timing.section].name
               : Name{};
}

Optional<uint32> AnimationCompositionTimingNumbers::FindSection(uint32 section) const noexcept {
    return animation_composition_timing_numbers::FindTiming(sections_, sectionTimings_, section);
}

Optional<uint32> AnimationCompositionTimingNumbers::FindEvent(uint32 event) const noexcept {
    return animation_composition_timing_numbers::FindTiming(events_, eventTimings_, event);
}

} // namespace rocks::editor
