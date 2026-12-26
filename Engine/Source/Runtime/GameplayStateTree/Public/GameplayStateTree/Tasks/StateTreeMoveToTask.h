#pragma once

#include <GameplayStateTree/Tasks/StateTreeAiActionTask.h>
#include <GameplayStateTree/Tasks/StateTreeMoveToTaskInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

struct AiSettings;

// AI의 Pawn을 위치나 Actor로 옮기는 task다(UE FStateTreeMoveToTask — Docs/Design/StateTree 12.8절).
// 도착하면 성공, 갈 수 없거나 이동이 끊기면 실패로 끝난다. 상태를 나가면 이동도 멈춘다.
//
// targetActor로 갈 때는 경로가 Actor를 따라간다. destination을 binding으로 받으면 그 값이 바뀔 때
// 다시 움직인다. 둘 다 trackMovingGoal이 참일 때다.
//
// 사용 예: 순찰 상태에 두고 destination을 부모 상태의 매개변수 PatrolPoint에 묶는다. 성공하면 다음
// 지점을 고르는 상태로 넘어간다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeMoveToTask final : public StateTreeAiActionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeMoveToTask(Allocator& allocator) noexcept
        : StateTreeAiActionTask(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 프로젝트 AI 설정 값을 instance의 기본값에 쓴다. 새 노드를 만드는 편집기가 부른다. 반경,
    // 옆걸음, 부분 경로, 도착 판정 둘이 바뀐다.
    void ApplyAiSettings(const AiSettings& settings) noexcept;

    // 묶지 않은 매개변수의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeMoveToTaskInstanceData instance;
};

} // namespace rocks
