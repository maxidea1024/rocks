#include <MaterialSchema/MaterialDoubleSplit.h>

#include <DeterministicMath/DeterministicMath.h>
#include <MaterialSchema/MaterialConstantProgram.h>

// Double 값(LWC) 나누기다(헤더 주석 — Docs/Design/MaterialSystem 6.9절, Ignis 14.9.2절).
namespace rocks::material {

MaterialDoubleParts SplitMaterialDouble(double value) noexcept {
    const double tile = deterministic::Floor(value / MaterialDoubleTileSize + 0.5);
    MaterialDoubleParts parts;
    parts.tile = static_cast<float>(tile);
    parts.offset = static_cast<float>(value - tile * MaterialDoubleTileSize);
    return parts;
}

} // namespace rocks::material
