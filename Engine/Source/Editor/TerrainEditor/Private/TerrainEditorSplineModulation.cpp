// 편집 World의 에셋에서 읽는 spline 감쇠 변조(Docs/Design/Terrain 8.12.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <TerrainEditor/TerrainEditorSplineModulation.h>

namespace rocks {

Result<TerrainOpenedAsset> TerrainEditorSplineModulation::Open(const AssetId& asset) noexcept {
    return TerrainEditorOpenAsset(services_, asset);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
