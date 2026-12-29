#pragma once

#include <Base/Types.h>

namespace rocks {

// 물리 재질 마스크의 색이다(Docs/Design/PhysicsModule 14.3절, UE EPhysicalMaterialMaskColor —
// 번호가 같다). 머티리얼의 물리 재질 칸 번호이기도 하다.
enum class MaterialMaskColor : uint8 {
    Red,
    Green,
    Blue,
    Cyan,
    Magenta,
    Yellow,
    White,
    Black
};

inline constexpr usize MaterialMaskColorCount = 8;
// 여덟 색이 아닌 텍셀의 번호다.
inline constexpr uint8 MaterialMaskNoColor = 0xF;

} // namespace rocks
