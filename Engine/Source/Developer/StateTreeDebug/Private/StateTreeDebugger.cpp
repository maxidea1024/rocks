#include <StateTreeDebug/StateTreeDebugger.h>

#include <StateTreeDebug/StateTreeRecording.h>
#include <StateTreeDebug/StateTreeTimeline.h>

// 기록을 시각으로 훑는 디버거 모델이다(Docs/Design/StateTree 14.7절).
namespace rocks {

StateTreeDebugger::StateTreeDebugger(const StateTreeRecording& recording) noexcept
    : recording_(&recording) {
}

const StateTreeTimeline* StateTreeDebugger::Selected() const noexcept {
    return recording_->FindInstance(instance_);
}

const StateTreeRecordedFrame* StateTreeDebugger::Frame() const noexcept {
    const StateTreeTimeline* const timeline = Selected();
    return timeline != nullptr ? timeline->FrameAt(scrubTime_) : nullptr;
}

Span<const StateTreeRecordedEvent> StateTreeDebugger::FrameEvents() const noexcept {
    const StateTreeRecordedFrame* const frame = Frame();
    return frame != nullptr ? Selected()->Events().Mid(frame->firstEvent, frame->eventCount)
                            : Span<const StateTreeRecordedEvent>();
}

Span<const StateTreeRecordedState> StateTreeDebugger::ActivePath() const noexcept {
    const StateTreeRecordedFrame* const frame = Frame();
    return frame != nullptr ? Selected()->PathAfter(frame->firstEvent + frame->eventCount)
                            : Span<const StateTreeRecordedState>();
}

bool StateTreeDebugger::IsRunningAt(uint64 instance, double seconds) const noexcept {
    const StateTreeTimeline* const timeline = recording_->FindInstance(instance);
    if (timeline == nullptr || timeline->FrameAt(seconds) == nullptr) {
        return false;
    }

    const Span<const StateTreeRecordedFrame> frames = timeline->Frames();
    return timeline->IsRunning() || seconds <= frames[frames.Size() - 1].worldTime;
}

const StateTreeRecordedFrame* StateTreeDebugger::PreviousFrame() const noexcept {
    const StateTreeRecordedFrame* const frame = Frame();
    return frame != nullptr && frame != Selected()->Frames().Data() ? frame - 1 : nullptr;
}

const StateTreeRecordedFrame* StateTreeDebugger::NextFrame() const noexcept {
    const StateTreeTimeline* const timeline = Selected();
    if (timeline == nullptr || timeline->Frames().IsEmpty()) {
        return nullptr;
    }

    const Span<const StateTreeRecordedFrame> frames = timeline->Frames();
    const StateTreeRecordedFrame* const frame = Frame();
    if (frame == nullptr) {
        return frames.Data();
    }

    return frame + 1 != frames.Data() + frames.Size() ? frame + 1 : nullptr;
}

const StateTreeRecordedFrame* StateTreeDebugger::PreviousChange() const noexcept {
    const StateTreeRecordedFrame* const frame = Frame();
    if (frame == nullptr) {
        return nullptr;
    }

    const StateTreeRecordedFrame* found = nullptr;
    for (const uint32 change : Selected()->PathChanges()) {
        if (change >= frame->firstEvent) {
            break;
        }

        found = Selected()->FrameOf(change);
    }

    return found;
}

const StateTreeRecordedFrame* StateTreeDebugger::NextChange() const noexcept {
    const StateTreeTimeline* const timeline = Selected();
    if (timeline == nullptr) {
        return nullptr;
    }

    const StateTreeRecordedFrame* const frame = Frame();
    const uint32 shown = frame != nullptr ? frame->firstEvent + frame->eventCount : 0;
    for (const uint32 change : timeline->PathChanges()) {
        if (change >= shown) {
            return timeline->FrameOf(change);
        }
    }

    return nullptr;
}

bool StateTreeDebugger::StepTo(const StateTreeRecordedFrame* frame) noexcept {
    if (frame == nullptr) {
        return false;
    }

    scrubTime_ = frame->worldTime;
    return true;
}

bool StateTreeDebugger::StepToPreviousFrame() noexcept {
    return StepTo(PreviousFrame());
}

bool StateTreeDebugger::StepToNextFrame() noexcept {
    return StepTo(NextFrame());
}

bool StateTreeDebugger::StepToPreviousChange() noexcept {
    return StepTo(PreviousChange());
}

bool StateTreeDebugger::StepToNextChange() noexcept {
    return StepTo(NextChange());
}

bool StateTreeDebugger::HasPreviousFrame() const noexcept {
    return PreviousFrame() != nullptr;
}

bool StateTreeDebugger::HasNextFrame() const noexcept {
    return NextFrame() != nullptr;
}

bool StateTreeDebugger::HasPreviousChange() const noexcept {
    return PreviousChange() != nullptr;
}

bool StateTreeDebugger::HasNextChange() const noexcept {
    return NextChange() != nullptr;
}

} // namespace rocks
