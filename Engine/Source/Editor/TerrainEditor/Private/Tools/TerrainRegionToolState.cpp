// Copy/Paste 도구의 지금 값(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainRegionToolState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>

namespace rocks {

Optional<TerrainRegionToolState>
TerrainRegionToolState::Read(const TerrainToolDocument& document) noexcept {
    auto borrow = document.Read();
    auto settings =
        borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
    if (!settings) {
        Log::Error(LogTerrainEditor, "The terrain tool settings could not be read: {Error}",
                   ErrorCodeName(settings.Error()));
        return {};
    }

    const TerrainToolSettings& value = *settings.Value();
    TerrainRegionToolState state;
    state.box.location = value.regionLocation;
    state.box.yaw = value.regionRotation;
    state.box.size = value.regionSize;
    // 패널에서 음수를 칠 수 있다. 높이는 뒤집지 않는다.
    state.box.size.z = math::Max(math::Abs(value.regionSize.z), MinSize);
    state.heights.base = value.regionHeightBase;
    state.heights.scale = value.regionHeightScale;
    state.values = value.region;
    state.isPlaced = value.HasRegion();
    return state;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
