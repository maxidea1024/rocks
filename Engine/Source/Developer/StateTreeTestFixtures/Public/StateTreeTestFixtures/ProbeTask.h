#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTask.h>
#include <StateTree/StateTreeTypes.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTreeTestFixtures/ProbeStopPoint.h>
#include <StateTreeTestFixtures/TestCallLog.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks {
class PropertyBag;
class StateTreeRuntimeTask;
} // namespace rocks

namespace rocks::state_tree_fixture {

class PropertyRefCallback;

// 실행 시험 task다(Docs/Design/StateTree 4.14절). 콜백마다 log에 기록하고 정한 결과를 돌려준다.
// instance value는 Tick 수다(기본값부터 센다).
ROCKS_CLASS()
class ProbeTask final : public StateTreeTask {
    ROCKS_GENERATED_BODY()

public:
    explicit ProbeTask(Allocator& allocator) noexcept : StateTreeTask(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    Result<void> CompileInstance(StateTreeBuildContext& context,
                                 void* instance) const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override {
        return runtimeDefaults;
    }

    // EnterState 결과다.
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeRunStatus enterResult = StateTreeRunStatus::Running;
    // Tick 결과다(ticksBeforeResult번은 Running).
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeRunStatus tickResult = StateTreeRunStatus::Running;
    ROCKS_PROPERTY(Edit, Category = "Test") int32 ticksBeforeResult = 0;
    // 실행 노드 동작 마커다(UE bShouldCallTick·bShouldStateChangeOnReselect·
    // bShouldAffectTransitions).
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldCallTick = true;
    // shouldCallTick이 거짓일 때 event가 있으면 Tick을 부른다(UE bShouldCallTickOnlyOnEvents —
    // 9.8절).
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldCallTickOnlyOnEvents = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldStateChangeOnReselect = true;
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldAffectTransitions = false;
    // binding 복사 마커다(UE
    // bShouldCopyBoundPropertiesOnTick·bShouldCopyBoundPropertiesOnExitState).
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldCopyBoundPropertiesOnTick = true;
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldCopyBoundPropertiesOnExitState = true;
    // 이 콜백에서 실행 문맥 Stop(stopStatus)을 부른다.
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeStopPoint stopIn = ProbeStopPoint::None;
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeRunStatus stopStatus = StateTreeRunStatus::Stopped;
    // 이 콜백에서 실행 문맥 Start·Tick을 다시 부르고 결과를 기록한다(갱신 중 호출 시험).
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeStopPoint restartIn = ProbeStopPoint::None;
    // 참이면 restartIn에서 Start·Tick 대신 TickUpdateTasks·TickTriggerTransitions를 부른다(둘 다
    // ReentrantTick으로 기록 — 5.7절).
    ROCKS_PROPERTY(Edit, Category = "Test") bool restartSplit = false;
    // 이 콜백에서 FinishTask(finishType)를 부른다(5.7절). finishTwice면 이어서 finishSecondType으로
    // 한 번 더 부른다.
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeStopPoint finishIn = ProbeStopPoint::None;
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeFinishTaskType finishType = StateTreeFinishTaskType::Succeeded;
    ROCKS_PROPERTY(Edit, Category = "Test") bool finishTwice = false;
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeFinishTaskType finishSecondType = StateTreeFinishTaskType::Succeeded;
    // 이 콜백에서 RequestTransition(requestTarget, requestPriority, requestFallback)을
    // requestCount번 부른다(5.7절).
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeStopPoint requestIn = ProbeStopPoint::None;
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeTransitionPriority requestPriority = StateTreeTransitionPriority::Normal;
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeSelectionFallback requestFallback = StateTreeSelectionFallback::None;
    ROCKS_PROPERTY(Edit, Category = "Test") int32 requestCount = 1;
    // 참이면 끝내기·요청을 콜백 안에서 같은 실행 상태로 새로 만든 문맥으로 부른다(지금 노드·지금
    // 상태 마커가 없다 — 5.6절).
    ROCKS_PROPERTY(Edit, Category = "Test") bool freshContext = false;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // CompileInstance가 돌려줄 오류다(None이면 성공).
    ROCKS_NATIVE() ErrorCode compileError = ErrorCode::None;
    // CompileInstance가 instance value에 더한다.
    ROCKS_NATIVE() int32 compileAdds = 0;
    // CompileInstance에서 빈 형식을 외부 data로 연결하고 실패를 무시한다.
    ROCKS_NATIVE() bool compileLinkFails = false;
    // CompileInstance에서 태그 사전과 객체 접근을 요구한다.
    ROCKS_NATIVE() bool compileNeedsAccess = false;
    // 있으면 실행 runtime data의 기본값이다(ProbeExecutionRuntimeData — 빌드 동안 살아 있어야
    // 한다).
    ROCKS_NATIVE() StateTreeInstanceDefaults runtimeDefaults;
    // 기록부와 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() TestCallLog* log = nullptr;
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 요청 대상 칸이다(시험이 빌드 뒤 handle을 넣는다 — 비면 무효 handle, 곧 None 대상).
    ROCKS_NATIVE() const StateTreeStateHandle* requestTarget = nullptr;
    // 실행 노드가 만들어질 때 자기 주소를 넣을 칸이다(다른 task·바깥에서 끝내기 시험).
    ROCKS_NATIVE() const StateTreeRuntimeTask** publishSelf = nullptr;
    // 있으면 FinishTask에 자기 대신 이 칸의 task를 넘긴다(지금 노드가 아닌 task 끝내기 — SRD39).
    ROCKS_NATIVE() const StateTreeRuntimeTask* const* finishOther = nullptr;
    // 있으면 EnterState에서 이 묶음으로 SetGlobalParameters를 부른다(8.8절).
    ROCKS_NATIVE() const PropertyBag* newGlobalParameters = nullptr;
    // 있으면 EnterState·Tick·ExitState·TriggerTransitions에서 기록 바로 뒤에 부른다(event 보내기
    // 시험 — 9.9절).
    ROCKS_NATIVE() PropertyRefCallback* callback = nullptr;
};

} // namespace rocks::state_tree_fixture
