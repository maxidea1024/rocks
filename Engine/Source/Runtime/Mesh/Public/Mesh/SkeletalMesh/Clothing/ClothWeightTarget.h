#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 천 weight map의 대상이다(Docs/Design/ClothSimulation 2.3절·7.2절). UE EWeightMapTargetCommon
// (CRC/Public/PointWeightMap.h)과 EChaosWeightMapTarget(CC/Private/ChaosCloth/
// ChaosWeightMapTarget.h:10–36)의 값을 번호 그대로 하나로 합쳤다 — 가져오기가 번호를 그대로 옮긴다.
namespace rocks {

ROCKS_ENUM()
enum class ClothWeightTarget : uint8 {
    None = 0,
    // 입자가 skin 위치에서 벗어날 수 있는 거리(cm)다.
    MaxDistance = 1,
    BackstopDistance = 2,
    BackstopRadius = 3,
    AnimDriveStiffness = 4,
    AnimDriveDamping = 5,
    // 여기부터 UE FirstUserTarget(6)이다.
    TetherStiffness = 6,
    TetherScale = 7,
    Drag = 8,
    Lift = 9,
    EdgeStiffness = 10,
    BendingStiffness = 11,
    AreaStiffness = 12,
    BucklingStiffness = 13,
    Pressure = 14,
    FlatnessRatio = 15,
    OuterDrag = 16,
    OuterLift = 17,
    // UE LastUserTarget(200) 바로 다음이다(PointWeightMap.h:21–23).
    TetherEndsMask = 201
};

} // namespace rocks
