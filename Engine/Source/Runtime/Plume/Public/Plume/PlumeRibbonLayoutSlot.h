#pragma once

#include <Base/Types.h>

namespace rocks {

// Ribbon 렌더러가 읽는 입자 값 자리다(UE ENiagaraRibbonVFLayout 순서 — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). Prev*는 정밀 motion vector일 때만 채운다.
enum class PlumeRibbonLayoutSlot : uint8 {
    Position = 0,
    Velocity = 1,
    Color = 2,
    Width = 3,
    Twist = 4,
    Facing = 5,
    NormalizedAge = 6,
    MaterialRandom = 7,
    MaterialParam0 = 8,
    MaterialParam1 = 9,
    MaterialParam2 = 10,
    MaterialParam3 = 11,
    DistanceFromStart = 12,
    U0Override = 13,
    V0RangeOverride = 14,
    U1Override = 15,
    V1RangeOverride = 16,
    PrevPosition = 17,
    PrevRibbonWidth = 18,
    PrevRibbonFacing = 19,
    PrevRibbonTwist = 20,
};

// 이전 값이 아닌 자리 수다(UE Ribbon enum에는 없다 — Num은 이전 값까지 21이고 Prev 넷이 끝에 있다).
inline constexpr uint32 PlumeRibbonLayoutDefaultSlotCount = 17;
// 모든 자리 수다.
inline constexpr uint32 PlumeRibbonLayoutSlotCount = 21;

static_assert(static_cast<uint32>(PlumeRibbonLayoutSlot::PrevPosition) ==
                  PlumeRibbonLayoutDefaultSlotCount,
              "previous slots start right after the default slots");
static_assert(static_cast<uint32>(PlumeRibbonLayoutSlot::PrevRibbonTwist) + 1 ==
                  PlumeRibbonLayoutSlotCount,
              "the slot count covers every slot");

} // namespace rocks
