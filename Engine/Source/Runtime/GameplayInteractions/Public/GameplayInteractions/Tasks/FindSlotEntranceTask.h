#pragma once

#include <GameplayInteractions/Tasks/FindSlotEntranceTaskInstanceData.h>
#include <GameplayInteractions/Tasks/InteractionTask.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <SmartObjects/SmartObjectEntranceSelection.h>
#include <SmartObjects/SmartObjectLocationType.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// 자리의 입구나 출구를 찾는 task다(UE FStateTreeTask_FindSlotEntranceLocation —
// Docs/Design/SmartObject 6.5절). 들어갈 때 한 번 찾고, 쓸 수 있는 것이 없으면 실패다. 고르는
// 규칙과 확인은 SmartObjectSubsystem::FindEntrance와 같다.
//
// 사용 예: 일어나기 전에 나갈 곳을 찾는다. locationType = Exit로 두고, 다음 이동의 목적지를
// entranceTransform.translation에 묶는다.
ROCKS_CLASS(DisplayName = "Find Slot Entrance")
class ROCKS_GAMEPLAYINTERACTIONS_API FindSlotEntranceTask final : public InteractionTask {
    ROCKS_GENERATED_BODY()

public:
    explicit FindSlotEntranceTask(Allocator& allocator) noexcept
        : InteractionTask(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter") FindSlotEntranceTaskInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    SmartObjectLocationType locationType = SmartObjectLocationType::Entry;
    // NearestToSearchLocation이면 actor의 위치에서 잰다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    SmartObjectEntranceSelection selection = SmartObjectEntranceSelection::First;
    // 입구를 navmesh로 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool projectNavigation = true;
    // 입구를 바닥에 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool traceGround = true;
    // 입구에서 자리까지 가는 길을 확인한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool checkTransition = true;
    // 입구에 actor가 설 수 있는지 확인한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool checkEntranceOverlap = true;
    // 자리에 actor가 들어갈 수 있는지 확인한다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool checkSlotOverlap = true;
    // 방향의 yaw만 남긴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool keepUpright = true;
    // 맞는 입구가 정의에 없으면 자리의 위치를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool useSlotLocationAsFallback = false;
    // 비면 actor의 SmartObjectUserComponent가 정한 것이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    ClassRef<SmartObjectSlotValidationFilter> validationFilter;
};

} // namespace rocks
