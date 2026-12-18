#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeTask.h>
#include <StateTree/StateTreeTypes.h>
#include <StateTreeTestFixtures/ProbeStopPoint.h>
#include <StateTreeTestFixtures/TestCallLog.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks::state_tree_fixture {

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
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldStateChangeOnReselect = true;
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldAffectTransitions = false;
    // 이 콜백에서 실행 문맥 Stop(stopStatus)을 부른다.
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeStopPoint stopIn = ProbeStopPoint::None;
    ROCKS_PROPERTY(Edit, Category = "Test")
    StateTreeRunStatus stopStatus = StateTreeRunStatus::Stopped;
    // 이 콜백에서 실행 문맥 Start·Tick을 다시 부르고 결과를 기록한다(갱신 중 호출 시험).
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeStopPoint restartIn = ProbeStopPoint::None;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // 기록부와 실행 노드 생존 수 칸이다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() TestCallLog* log = nullptr;
    ROCKS_NATIVE() int32* liveCounter = nullptr;
};

} // namespace rocks::state_tree_fixture
