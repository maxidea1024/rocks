#pragma once

#include <Ai/AiMoveDefaults.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Gameplay/Ai/AiController.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

class AiTaskMoveTo;

// StateTreeMoveToTask의 매개변수와 진행 상태다(UE FStateTreeMoveToTaskInstanceData). binding은
// 매개변수에만 닿는다.
ROCKS_STRUCT()
struct StateTreeMoveToTaskInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeMoveToTaskInstanceData(Allocator& allocator) noexcept : filter(allocator) {
    }

    // 움직일 AI다.
    ROCKS_PROPERTY(Edit, Category = "Context", BindContext)
    WeakObjectRef<AiController> aiController;
    // 갈 위치(cm)다. targetActor가 있으면 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") Vec3d destination;
    // 갈 Actor다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") WeakObjectRef<Actor> targetActor;
    // 목표에서 이만큼(cm) 안이면 도착이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0)
    float acceptableRadius = static_cast<float>(AiMoveDefaults::AcceptanceRadius);
    // 가는 동안 destination이 이만큼(cm) 넘게 바뀌면 다시 움직인다. acceptableRadius보다 작게 둔다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0) float destinationMoveTolerance = 0.0f;
    // 참이면 filter를 쓰고, 거짓이면 AI Controller의 기본 filter다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool overrideFilter = false;
    // 경로를 찾을 때 쓸 filter다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") NavQueryFilter filter;
    // 옆걸음을 허용한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    bool allowStrafe = AiMoveDefaults::AllowStrafing;
    // 목표에 닿지 못하면 가장 가까운 곳까지 간다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    bool allowPartialPath = AiMoveDefaults::AcceptPartialPaths;
    // 목표가 움직이면 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool trackMovingGoal = true;
    // 목표 위치가 navigation 위여야 한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool requireNavigableEndLocation = true;
    // 목표 위치를 먼저 navmesh에 투영한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool projectGoalLocation = true;
    // 도착 판정 거리에 AI의 반경을 더한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    bool reachTestIncludesAgentRadius = AiMoveDefaults::FinishMoveOnGoalOverlap;
    // 도착 판정 거리에 목표 Actor의 반경을 더한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    bool reachTestIncludesGoalRadius = AiMoveDefaults::FinishMoveOnGoalOverlap;

    // 도는 이동이다(들어가기와 나가기 사이에만 있다).
    ROCKS_NATIVE() SharedPtr<AiTaskMoveTo> move;
};

} // namespace rocks
