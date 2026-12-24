#pragma once

#include <Base/Types.h>

namespace rocks {

// Sprite 렌더러가 읽는 입자 값 자리다(UE ENiagaraSpriteVFLayout 순서 — Docs/Design/Plume/
// 10-Renderers/10.12-Pu6SpriteRenderer.ko.md 10.12.5절). Prev*는 정밀 motion vector일 때만 채운다.
enum class PlumeSpriteLayoutSlot : uint8 {
    Position = 0,
    Color = 1,
    Velocity = 2,
    Rotation = 3,
    Size = 4,
    Facing = 5,
    Alignment = 6,
    SubImage = 7,
    MaterialParam0 = 8,
    MaterialParam1 = 9,
    MaterialParam2 = 10,
    MaterialParam3 = 11,
    CameraOffset = 12,
    UvScale = 13,
    PivotOffset = 14,
    MaterialRandom = 15,
    CustomSorting = 16,
    NormalizedAge = 17,
    PrevPosition = 18,
    PrevVelocity = 19,
    PrevRotation = 20,
    PrevSize = 21,
    PrevFacing = 22,
    PrevAlignment = 23,
    PrevCameraOffset = 24,
    PrevPivotOffset = 25,
};

// 이전 값이 아닌 자리 수다(UE Num_Default).
inline constexpr uint32 PlumeSpriteLayoutDefaultSlotCount = 18;
// 모든 자리 수다(UE Num_Max).
inline constexpr uint32 PlumeSpriteLayoutSlotCount = 26;

static_assert(static_cast<uint32>(PlumeSpriteLayoutSlot::PrevPosition) ==
                  PlumeSpriteLayoutDefaultSlotCount,
              "previous slots start right after the default slots");
static_assert(static_cast<uint32>(PlumeSpriteLayoutSlot::PrevPivotOffset) + 1 ==
                  PlumeSpriteLayoutSlotCount,
              "the slot count covers every slot");

} // namespace rocks
