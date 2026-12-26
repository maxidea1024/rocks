#pragma once

#include <Core/Containers/Span.h>
#include <StateTreeDebug/StateTreeRecordedEvent.h>
#include <StateTreeDebug/StateTreeRecordedFrame.h>
#include <StateTreeDebug/StateTreeRecordedState.h>

namespace rocks {

class StateTreeRecording;
class StateTreeTimeline;

// 기록에서 실행 하나와 시각 하나를 골라 본다(UE FStateTreeDebugger·FScrubState — Docs/Design/
// StateTree 14.7절). 화면 없이 도는 디버거의 모델이다. 프레임과 활성 상태는 물을 때마다 시각에서
// 찾으므로, 보는 동안 기록이 늘거나 앞이 버려져도 된다.
//
// 사용 예:
//   StateTreeDebugger view(recorder.Recording());
//   view.SelectInstance(run);
//   view.SetScrubTime(recorder.Recording().LastWorldTime());
//   if (view.StepToPreviousChange()) {
//       for (const StateTreeRecordedState& state : view.ActivePath()) { ... }
//   }
class ROCKS_STATETREEDEBUG_API StateTreeDebugger {
public:
    // recording은 이 값보다 오래 살아야 한다.
    explicit StateTreeDebugger(const StateTreeRecording& recording) noexcept;

    // 볼 실행을 고른다(StateTreeTimeline::Instance). 0이면 고르지 않는다. 보는 시각은 그대로다.
    void SelectInstance(uint64 instance) noexcept {
        instance_ = instance;
    }

    uint64 SelectedInstance() const noexcept {
        return instance_;
    }

    // 고른 실행의 기록이다. 고르지 않았거나 기록에 없으면 nullptr이다. 기록이 바뀔 때까지
    // 유효하다.
    const StateTreeTimeline* Selected() const noexcept;

    // 보는 시각이다(World 시각, 초).
    void SetScrubTime(double seconds) noexcept {
        scrubTime_ = seconds;
    }

    double ScrubTime() const noexcept {
        return scrubTime_;
    }

    // 보이는 프레임이다: 보는 시각보다 늦지 않은 마지막 프레임. 첫 프레임 앞이면 nullptr이다. 아래
    // 셋 모두 기록이 바뀔 때까지 유효하다.
    const StateTreeRecordedFrame* Frame() const noexcept;
    Span<const StateTreeRecordedEvent> FrameEvents() const noexcept;
    // 보이는 프레임이 끝났을 때의 활성 상태다(바깥부터). 멈춘 뒤면 비어 있다.
    Span<const StateTreeRecordedState> ActivePath() const noexcept;

    // 실행이 그 시각에 돌고 있었는지다(UE IsActiveInstance).
    bool IsRunningAt(uint64 instance, double seconds) const noexcept;

    // 사건이 있는 앞뒤 프레임으로 보는 시각을 옮긴다. 갈 데가 없으면 거짓이고 그대로다.
    bool StepToPreviousFrame() noexcept;
    bool StepToNextFrame() noexcept;
    // 활성 상태가 바뀐 앞뒤 프레임으로 옮긴다.
    bool StepToPreviousChange() noexcept;
    bool StepToNextChange() noexcept;

    // 위 넷이 갈 수 있는지다(버튼을 켜고 끌 때).
    bool HasPreviousFrame() const noexcept;
    bool HasNextFrame() const noexcept;
    bool HasPreviousChange() const noexcept;
    bool HasNextChange() const noexcept;

private:
    // 갈 프레임을 찾는다. 없으면 nullptr이다.
    const StateTreeRecordedFrame* PreviousFrame() const noexcept;
    const StateTreeRecordedFrame* NextFrame() const noexcept;
    const StateTreeRecordedFrame* PreviousChange() const noexcept;
    const StateTreeRecordedFrame* NextChange() const noexcept;
    bool StepTo(const StateTreeRecordedFrame* frame) noexcept;

    const StateTreeRecording* recording_;
    uint64 instance_ = 0;
    double scrubTime_ = 0.0;
};

} // namespace rocks
