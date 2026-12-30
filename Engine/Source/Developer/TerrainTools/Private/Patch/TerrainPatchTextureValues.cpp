// 텍스처 패치가 정점에 주는 값(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatchPS.usf).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPatchHeightRounding.h"

#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Patch/TerrainPatchHeightTexture.h>
#include <TerrainTools/Patch/TerrainPatchWeightTexture.h>

namespace rocks {

namespace {

constexpr double PatchTextureFullWeight = 255.0;

} // namespace

uint16 TerrainPatchHeightTexture::HeightAt(int32 x, int32 y) const noexcept {
    return TerrainPatchHeightRounding::Merged(TerrainHeightCodec::MidValue +
                                              scale * (layer.value.At(x, y) - zero) + offset);
}

uint8 TerrainPatchWeightTexture::WeightAt(int32 x, int32 y) const noexcept {
    const double weight = math::Clamp(layer.value.At(x, y), 0.0, 1.0);
    return static_cast<uint8>(math::Floor(weight * PatchTextureFullWeight + 0.5));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
