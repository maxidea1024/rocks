#pragma once

#include <Base/Types.h>

namespace rocks {

// 리본 잇기 순서 열의 종류다(Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절 — UE CacheFromCompiledData).
enum class PlumeRibbonLinkOrderKind : uint8 {
    // 잇기 순서 열이 없다.
    None = 0,
    // float·half 열(ribbonLinkOrderBinding 또는 NormalizedAge).
    Float = 1,
    // int 열(Particles.UniqueID — linkOrderUseUniqueId).
    Int = 2,
};

} // namespace rocks
