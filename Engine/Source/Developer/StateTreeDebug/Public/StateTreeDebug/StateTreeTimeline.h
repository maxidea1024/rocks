#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <StateTreeDebug/StateTreeRecordedEvent.h>
#include <StateTreeDebug/StateTreeRecordedFrame.h>
#include <StateTreeDebug/StateTreeRecordedState.h>

namespace rocks {

// 실행 하나의 기록이다(UE FInstanceEventCollection — Docs/Design/StateTree 14.6절).
// StateTreeRecording이 만든다. 사건의 글과 활성 경로를 스스로 가진다.
//
// 사용 예:
//   for (const uint32 index : timeline.PathChanges()) {
//       for (const StateTreeRecordedState& state : timeline.PathOf(timeline.Events()[index])) {
//           ...
//       }
//   }
class ROCKS_STATETREEDEBUG_API StateTreeTimeline {
public:
    StateTreeTimeline(uint64 instance, Allocator& allocator) noexcept;
    ~StateTreeTimeline() noexcept;
    StateTreeTimeline(StateTreeTimeline&&) noexcept;
    StateTreeTimeline& operator=(StateTreeTimeline&&) noexcept;

    // StateTreeDebugEvent::instance다.
    uint64 Instance() const noexcept {
        return instance_;
    }

    // 이 실행을 노드로 돌린 실행이다(없으면 0).
    uint64 Host() const noexcept {
        return host_;
    }

    // 실행한 에셋이다. StateTree.Instance 기록이 없으면 0이다(아래 셋과 Host도 비어 있다).
    uint32 Asset() const noexcept {
        return asset_;
    }

    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    StringView OwnerName() const noexcept {
        return ownerName_.View();
    }

    StringView OwnerType() const noexcept {
        return ownerType_.View();
    }

    // 일어난 순서다.
    Span<const StateTreeRecordedEvent> Events() const noexcept {
        return events_.View();
    }

    // 사건이 있는 프레임이다. 빈틈 없이 Events를 나눈다.
    Span<const StateTreeRecordedFrame> Frames() const noexcept {
        return frames_.View();
    }

    // 활성 경로를 바꾼 ActiveStates 사건의 번호다. 같은 경로를 다시 알린 사건은 없다.
    Span<const uint32> PathChanges() const noexcept {
        return pathChanges_.View();
    }

    // 사건의 활성 경로다(바깥 상태부터). ActiveStates가 아니면 비어 있다.
    Span<const StateTreeRecordedState> PathOf(const StateTreeRecordedEvent& event) const noexcept;

    // 앞의 eventCount개 사건이 지난 뒤의 활성 경로다.
    Span<const StateTreeRecordedState> PathAfter(uint32 eventCount) const noexcept;

    // World 시각 seconds보다 늦지 않은 마지막 프레임이다. 첫 프레임 앞이면 nullptr이다.
    const StateTreeRecordedFrame* FrameAt(double seconds) const noexcept;
    // 사건이 든 프레임이다. event는 Events의 번호다.
    const StateTreeRecordedFrame* FrameOf(uint32 event) const noexcept;

    // 기록이 끝날 때 아직 돌고 있었는지다. 멈춤을 잃은 기록도 참이다.
    bool IsRunning() const noexcept;

    // 상한을 넘어 앞에서 버린 사건 수다(StateTreeRecorder). Events에는 없다.
    uint64 DroppedEvents() const noexcept {
        return droppedEvents_;
    }

    StringView TextOf(StateTreeRecordedText text) const noexcept;

    // 가진 글의 byte 수다.
    usize TextBytes() const noexcept {
        return text_.Size();
    }

private:
    friend class StateTreeRecorder;
    friend class StateTreeRecording;

    // 마지막 사건 뒤에 붙인다. World 시각이 앞 사건과 다르면 새 프레임이다. 실패하면 그대로다.
    Result<void> AddEvent(const StateTreeRecordedEvent& event) noexcept;
    // 마지막 사건의 경로가 그 앞의 활성 경로와 다르면 PathChanges에 넣는다. 자리는 AddEvent가
    // 마련했다.
    void AddPathChange() noexcept;
    Result<StateTreeRecordedText> AddText(StringView text) noexcept;
    // 남은 글이 bytes를 넘지 않게 하려면 앞에서 버릴 사건 수다. 마지막 사건은 남긴다.
    uint32 CountBeforeText(usize bytes) const noexcept;
    // 앞의 count개 사건과 그 글, 경로를 버린다. 마지막으로 버린 활성 경로는 남긴다.
    void DropEvents(uint32 count) noexcept;

    uint64 instance_;
    uint64 host_ = 0;
    ObjectHandle owner_;
    uint32 asset_ = 0;
    String ownerName_;
    String ownerType_;
    Array<StateTreeRecordedEvent> events_;
    Array<StateTreeRecordedFrame> frames_;
    Array<uint32> pathChanges_;
    Array<StateTreeRecordedState> paths_;
    Array<char> text_;
    // 남은 첫 사건 앞의 활성 경로다.
    StateTreeRecordedState keptPath_[StateTreeMaxActivePathStates];
    uint32 keptPathCount_ = 0;
    uint64 droppedEvents_ = 0;
};

} // namespace rocks
