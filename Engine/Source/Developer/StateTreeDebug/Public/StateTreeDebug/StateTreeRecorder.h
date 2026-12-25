#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <StateTree/Debugger/StateTreeDebugObserver.h>
#include <StateTree/Debugger/StateTreeDebugText.h>
#include <StateTreeDebug/StateTreeBreakpoint.h>
#include <StateTreeDebug/StateTreeBreakpointHit.h>
#include <StateTreeDebug/StateTreeRecorderOptions.h>
#include <StateTreeDebug/StateTreeRecording.h>

namespace rocks {

class ObjectRegistry;

namespace tags {
class TagDictionary;
} // namespace tags

// 받은 실행 사건을 기억에 바로 기록하고 중단점을 본다(Docs/Design/StateTree 14.7절). trace 파일을
// 거치지 않으므로 같은 process에서 도는 게임을 볼 때 쓴다.
//
// 사용 예(Tryout World를 보는 편집기):
//   StateTreeRecorder recorder(allocator, &world.Objects(), world.Access(), world.Tags());
//   recorder.onBreakpoint = Delegate<void(const StateTreeBreakpointHit&)>::CreateLambda(
//       [&world](const StateTreeBreakpointHit&) noexcept { world.SetDebugPaused(true); });
//   auto* debug = world.GetSubsystem<StateTreeDebugSubsystem>();
//   if (debug != nullptr && !debug->AddObserver(recorder)) { ... }
//   StateTreeDebugger view(recorder.Recording());
//
// 수명: registry와 tags는 사건을 받는 동안만 있으면 된다. World가 끝난 뒤에도 기록은 볼 수 있다.
// 스레드: 사건을 주는 스레드(World면 게임 스레드)에서만 쓴다.
class ROCKS_STATETREEDEBUG_API StateTreeRecorder final : public StateTreeDebugObserver {
public:
    // registry가 없으면 주인과 origin의 이름, 노드 값이 비고, tags가 없으면 event의 태그가 id
    // 글이다.
    explicit StateTreeRecorder(Allocator& allocator, ObjectRegistry* registry = nullptr,
                               const ObjectAccessContext& access = {},
                               const tags::TagDictionary* tags = nullptr,
                               const StateTreeRecorderOptions& options = {}) noexcept;
    ~StateTreeRecorder() noexcept override;

    StateTreeRecorder(const StateTreeRecorder&) = delete;
    StateTreeRecorder& operator=(const StateTreeRecorder&) = delete;

    // 지금까지의 기록이다. 사건이 올 때마다 바뀐다. 남기지 못한 사건은 LostRecords에 든다. 멈춤을
    // 받지 못한 실행(듣기를 먼저 그만둔 것)은 도는 것으로 남고, 에셋의 정의와 함께 Clear까지 버리지
    // 않는다.
    const StateTreeRecording& Recording() const noexcept {
        return recording_;
    }

    // 상한을 넘어 버린 끝난 실행의 수다.
    uint64 DroppedRuns() const noexcept {
        return droppedRuns_;
    }

    // 기록을 비운다. 도는 실행은 다음 사건부터 다시 남는다.
    void Clear() noexcept;

    // --- 중단점 ---

    // 이미 있으면 그대로 성공이다. 오류: 할당 실패.
    Result<void> AddBreakpoint(const StateTreeBreakpoint& breakpoint) noexcept;
    // 없으면 거짓이다.
    bool RemoveBreakpoint(const StateTreeBreakpoint& breakpoint) noexcept;
    void ClearBreakpoints() noexcept;

    Span<const StateTreeBreakpoint> Breakpoints() const noexcept {
        return breakpoints_.View();
    }

    // 이 실행의 중단점만 본다. 0이면 모든 실행이다.
    void SetBreakpointInstance(uint64 instance) noexcept {
        breakpointInstance_ = instance;
    }

    // 맞은 중단점이다. 없으면 nullptr이다. ClearHit까지 뒤에 맞은 것은 무시한다.
    const StateTreeBreakpointHit* Hit() const noexcept {
        return hit_.HasValue() ? &*hit_ : nullptr;
    }

    // 다시 중단점을 본다. 멈춘 World를 이어 돌릴 때 부른다.
    void ClearHit() noexcept {
        hit_.Reset();
    }

    // 중단점이 맞은 사건을 기록한 뒤 부른다. 실행기 안이므로 World를 멈추라고 청하기만 하고 tree를
    // 부르거나 기록을 비우지 않는다.
    Delegate<void(const StateTreeBreakpointHit&)> onBreakpoint;

    void OnStateTreeEvent(const StateTreeDebugEvent& event) noexcept override;

private:
    Result<void> Record(const StateTreeDebugEvent& event) noexcept;
    // templ의 이름과 id를 남긴다(이미 있으면 그대로).
    Result<void> Define(const StateTreeTemplate& templ) noexcept;
    // 사건을 낸 실행의 기록을 찾거나 만든다.
    Result<StateTreeTimeline*> Introduce(const StateTreeDebugEvent& event) noexcept;
    // 지금 활성 경로를 timeline에 더하고 자리를 event에 적는다.
    Result<void> AddPath(const StateTreeInstanceData& data, StateTreeTimeline& timeline,
                         StateTreeRecordedEvent& event) noexcept;
    Result<void> AddMessage(const StateTreeEvent& sent, StateTreeTimeline& timeline,
                            StateTreeRecordedEvent& event) noexcept;
    Result<void> AddValue(const StateTreeDebugEvent& source, StateTreeTimeline& timeline,
                          StateTreeRecordedEvent& event) noexcept;
    // 실행 하나가 가질 수 있는 사건 수와 글의 byte 수다.
    uint32 EventLimit() const noexcept;
    usize TextLimit() const noexcept;
    // 상한을 넘었으면 앞의 사건을 버린다.
    void TrimEvents(StateTreeTimeline& timeline) noexcept;
    void DropFinishedRuns() noexcept;
    void CheckBreakpoints(const StateTreeDebugEvent& event) noexcept;

    Allocator* allocator_;
    StateTreeDebugText text_;
    StateTreeRecorderOptions options_;
    StateTreeRecording recording_;
    Array<StateTreeBreakpoint> breakpoints_;
    Optional<StateTreeBreakpointHit> hit_;
    uint64 breakpointInstance_ = 0;
    uint64 droppedRuns_ = 0;
};

} // namespace rocks
