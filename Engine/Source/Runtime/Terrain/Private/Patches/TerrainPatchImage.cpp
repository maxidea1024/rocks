// 텍스처 패치가 읽는 값(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatchPS.usf의 샘플러).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchTexelSample.h"

#include <Terrain/Patches/TerrainPatchImage.h>

namespace rocks {

double TerrainPatchImage::Sample(const Vec2d& uv) const noexcept {
    return SampleTerrainPatchTexels(
        size, uv, [this](usize texel) noexcept { return static_cast<double>(values[texel]); });
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
