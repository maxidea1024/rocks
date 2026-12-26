#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectEntrancePriority.h>
#include <Tags/Tag.h>

namespace rocks {

// 자리로 다가가거나 자리에서 나오는 위치 하나다(UE FSmartObjectSlotEntranceAnnotation —
// Docs/Design/SmartObject 5.1절). SmartObjectSlotDefinition::definitionData에 입구마다 하나씩
// 넣는다. 위치와 방향은 자리 기준이고, 방향은 들어갈 때 보는 쪽이다. 예: 벤치 자리의 왼쪽과
// 오른쪽 입구.
//
// 사용 예:
//   InstancedStruct<> data;
//   if (data.Emplace<SmartObjectSlotEntrance>(types, allocator)) {
//       data.Get<SmartObjectSlotEntrance>()->offset = Vec3d(60.0, 0.0, 0.0);
//       (void)slot.definitionData.TryPushBack(Move(data));
//   }
ROCKS_STRUCT(DisplayName = "Entrance")
struct SmartObjectSlotEntrance {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectSlotEntrance(Allocator& allocator) noexcept : tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Entrance", Units = "Centimeters") Vec3d offset;
    ROCKS_PROPERTY(Edit, Category = "Entrance") Rotator<double> rotation;
    // 찾은 결과에 그대로 싣는 태그다. 예: 들어가는 동작의 종류.
    ROCKS_PROPERTY(Edit, Category = "Entrance") tags::TagSet tags;
    // 들어갈 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Entrance") bool isEntry = true;
    // 나올 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Entrance") bool isExit = true;
    // 입구를 바닥에 맞춘다. 바닥이 없으면 쓸 수 없는 입구다.
    ROCKS_PROPERTY(Edit, Category = "Entrance") bool traceGroundLocation = true;
    // 입구와 자리 사이를 캡슐로 확인한다. 막혔으면 쓸 수 없는 입구다.
    ROCKS_PROPERTY(Edit, Category = "Entrance") bool checkTransitionTrajectory = false;
    ROCKS_PROPERTY(Edit, Category = "Entrance")
    SmartObjectEntrancePriority priority = SmartObjectEntrancePriority::Normal;
    // 확인하는 캡슐의 입구 쪽 끝과 자리 쪽 끝의 높이, 그 반지름이다(cm).
    ROCKS_PROPERTY(Edit, Category = "Entrance", Units = "Centimeters",
                   EnableIf = "checkTransitionTrajectory")
    float trajectoryStartHeight = 80.0f;
    ROCKS_PROPERTY(Edit, Category = "Entrance", Units = "Centimeters",
                   EnableIf = "checkTransitionTrajectory")
    float trajectorySlotHeight = 40.0f;
    ROCKS_PROPERTY(Edit, Category = "Entrance", Min = 0, Units = "Centimeters",
                   EnableIf = "checkTransitionTrajectory")
    float transitionCheckRadius = 10.0f;
};

} // namespace rocks
