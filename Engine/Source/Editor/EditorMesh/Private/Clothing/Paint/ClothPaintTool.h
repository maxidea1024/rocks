#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 천 칠하기 도구다(Docs/Design/MeshEditor 14.3절 — UE FClothPainter::Tools와 같은 차례).
enum class ClothPaintTool : uint8 {
    Brush,
    Gradient,
    Smooth,
    Fill
};

inline constexpr usize ClothPaintToolCount = 4;

} // namespace rocks::editor
