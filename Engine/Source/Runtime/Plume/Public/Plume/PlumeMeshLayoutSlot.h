#pragma once

#include <Base/Types.h>

namespace rocks {

// Mesh 렌더러가 읽는 입자 값 자리다(UE ENiagaraMeshVFLayout 순서 — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). Prev*는 정밀 motion vector일 때만 채운다.
enum class PlumeMeshLayoutSlot : uint8 {
    Position = 0,
    Velocity = 1,
    Color = 2,
    Scale = 3,
    Rotation = 4,
    MaterialRandom = 5,
    NormalizedAge = 6,
    CustomSorting = 7,
    SubImage = 8,
    DynamicParam0 = 9,
    DynamicParam1 = 10,
    DynamicParam2 = 11,
    DynamicParam3 = 12,
    CameraOffset = 13,
    PrevPosition = 14,
    PrevScale = 15,
    PrevRotation = 16,
    PrevCameraOffset = 17,
    PrevVelocity = 18,
};

// 이전 값이 아닌 자리 수다(UE Num_Default).
inline constexpr uint32 PlumeMeshLayoutDefaultSlotCount = 14;
// 모든 자리 수다.
inline constexpr uint32 PlumeMeshLayoutSlotCount = 19;

static_assert(static_cast<uint32>(PlumeMeshLayoutSlot::PrevPosition) ==
                  PlumeMeshLayoutDefaultSlotCount,
              "previous slots start right after the default slots");
static_assert(static_cast<uint32>(PlumeMeshLayoutSlot::PrevVelocity) + 1 ==
                  PlumeMeshLayoutSlotCount,
              "the slot count covers every slot");

} // namespace rocks
