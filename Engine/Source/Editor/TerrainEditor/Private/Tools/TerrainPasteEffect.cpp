// 복사한 영역을 붙이는 붓의 적용(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainPasteEffect.h"
#include "TerrainToolTarget.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <TerrainTools/Region/TerrainRegionClip.h>
#include <TerrainTools/Region/TerrainRegionPaste.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>

namespace rocks {

TerrainPasteEffect::TerrainPasteEffect(TerrainToolTarget& target,
                                       SharedPtr<const TerrainRegionClip> clip,
                                       const TerrainRegionPasteOptions& options) noexcept
    : target_(target), terrainGuid_(target.TerrainGuid()), layerGuid_(target.EditLayer()),
      clip_(Move(clip)), options_(options) {
    ROCKS_ASSERT(clip_);
}

StringView TerrainPasteEffect::Title() const noexcept {
    return "Terrain Editing: Region Copy/Paste";
}

Result<void> TerrainPasteEffect::Apply(const TerrainBrushInput& input,
                                       TerrainChangeSink& sink) noexcept {
    if (isApplied_ && input.brush.kind == TerrainBrushKind::Region) {
        return Result<void>::Success();
    }

    if (!isApplied_) {
        WarnMissingLayers();
        isApplied_ = true;
    }

    auto changed = PasteTerrainRegion(target_.GetWorld(), terrainGuid_, layerGuid_, *clip_,
                                      options_, input.values, input.brush, input.positions, sink);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

void TerrainPasteEffect::WarnMissingLayers() const noexcept {
    const TerrainInfo* info = target_.Info();
    const usize missing = info != nullptr ? CountMissingTerrainRegionLayers(*info, *clip_) : 0;
    if (missing > 0) {
        Log::Warning(LogTerrainEditor,
                     "{Count} paint layers of the copied region are not in this terrain and were "
                     "not pasted",
                     missing);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
