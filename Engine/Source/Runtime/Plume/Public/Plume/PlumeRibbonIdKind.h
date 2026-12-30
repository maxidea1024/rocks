#pragma once

#include <Base/Types.h>

namespace rocks {

// 리본 번호 열의 종류다(Docs/Design/Plume/
// 10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.5절 — UE
// RibbonIdAccessor·RibbonFullIDAccessor).
enum class PlumeRibbonIdKind : uint8 {
    // 리본 번호 열이 없다(리본 하나).
    None = 0,
    // id 열(int32 둘 — 번호·acquire tag).
    FullId = 1,
    // int 열.
    Int = 2,
};

} // namespace rocks
