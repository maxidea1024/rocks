#pragma once

#include <Base/Types.h>

namespace rocks {

// Light 렌더러가 읽는 입자 값 자리다(UE 광원 accessor 순서 — Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절). Enabled는 bool, VisibilityTag·
// LightId는 int 열이고 그 자리의 열 번호는 int32 열이다.
enum class PlumeLightLayoutSlot : uint8 {
    Position = 0,
    Color = 1,
    Radius = 2,
    Exponent = 3,
    Scattering = 4,
    Enabled = 5,
    VisibilityTag = 6,
    // Particles.UniqueID 고정(binding 아님 — UE LightIdAccessor).
    LightId = 7,
    SpecularScale = 8,
    DiffuseScale = 9,
};

// 모든 자리 수다.
inline constexpr uint32 PlumeLightLayoutSlotCount = 10;

static_assert(static_cast<uint32>(PlumeLightLayoutSlot::DiffuseScale) + 1 ==
                  PlumeLightLayoutSlotCount,
              "the slot count covers every slot");

} // namespace rocks
