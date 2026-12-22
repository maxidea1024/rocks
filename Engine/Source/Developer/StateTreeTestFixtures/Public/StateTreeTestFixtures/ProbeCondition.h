#pragma once

#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTreeTestFixtures/ProbeAllocatingInstanceData.h>
#include <StateTreeTestFixtures/TestCallLog.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>

namespace rocks::state_tree_fixture {

// 실행 시험 condition이다(Docs/Design/StateTree 4.14절). TestCondition마다 그때 instance value를
// 기록하고 값을 바꾼다(평가 범위 instance가 평가마다 기본값인지 본다). result를 돌려준다.
ROCKS_CLASS()
class ProbeCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit ProbeCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator), allocating(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    StateTreeInstanceDefaults ExecutionRuntimeDefaults() const noexcept override {
        return runtimeDefaults;
    }

    ROCKS_PROPERTY(Edit, Category = "Test") bool result = true;
    // 참이면 result 대신 instance value가 expectedValue인지를 돌려준다(binding이 준 값으로 고르기 —
    // 9.9절).
    ROCKS_PROPERTY(Edit, Category = "Test") bool compareValue = false;
    ROCKS_PROPERTY(Edit, Category = "Test") int32 expectedValue = 0;
    // 상태 변화 event를 받는다(UE bHasShouldCallStateChangeEvents).
    ROCKS_PROPERTY(Edit, Category = "Test") bool stateChangeEvents = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool shouldStateChangeOnReselect = true;
    ROCKS_PROPERTY(Edit, Category = "Test") TestTaskInstanceData instance;
    // 참이면 instance 형식이 allocating이다(복사가 allocator를 거쳐 평가 범위 instance 만들기
    // 실패를 낸다).
    ROCKS_PROPERTY(Edit, Category = "Test") bool allocatingInstance = false;
    ROCKS_PROPERTY(Edit, Category = "Test") ProbeAllocatingInstanceData allocating;
    // 있으면 실행 runtime data의 기본값이다(ProbeExecutionRuntimeData — 빌드 동안 살아 있어야
    // 한다).
    ROCKS_NATIVE() StateTreeInstanceDefaults runtimeDefaults;
    ROCKS_NATIVE() TestCallLog* log = nullptr;
    ROCKS_NATIVE() int32* liveCounter = nullptr;
    // 있으면 result 대신 이 칸을 평가 때 읽는다(시험이 실행 중 값을 바꾼다).
    ROCKS_NATIVE() const bool* resultSource = nullptr;
    // 참이면 TestCondition에서 RequestTransition(requestTarget)을 부른다(condition 안 바로 처리
    // 거부 시험 — SRD37).
    ROCKS_PROPERTY(Edit, Category = "Test") bool requestInTest = false;
    // 참이면 그 요청을 ctx.InstanceData()로 새로 만든 문맥으로 부른다(마커가 없어 대기열로 간다 —
    // 소비 중 넣은 요청 시험, SRD40).
    ROCKS_PROPERTY(Edit, Category = "Test") bool requestFresh = false;
    // 요청 대상 칸이다(시험이 빌드 뒤 handle을 넣는다 — 비면 무효 handle).
    ROCKS_NATIVE() const StateTreeStateHandle* requestTarget = nullptr;
    // 있으면 TestCondition에서 이 묶음으로 SetGlobalParameters를 부른다(선택 도중 바꾸기 — 8.8절).
    ROCKS_NATIVE() const PropertyBag* newGlobalParameters = nullptr;
};

} // namespace rocks::state_tree_fixture
