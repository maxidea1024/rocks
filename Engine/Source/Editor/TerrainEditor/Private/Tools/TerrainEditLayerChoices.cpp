// 지형마다 고른 edit layer(Docs/Design/Terrain 8.11.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainEditLayerChoices.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

TerrainEditLayerChoices::TerrainEditLayerChoices() noexcept : choices_(TerrainAllocator()) {
}

Guid TerrainEditLayerChoices::Find(const Guid& terrain) const noexcept {
    for (const Choice& choice : choices_) {
        if (choice.terrain == terrain) {
            return choice.layer;
        }
    }

    return {};
}

void TerrainEditLayerChoices::Set(const Guid& terrain, const Guid& layer) noexcept {
    if (terrain == Guid{}) {
        return;
    }

    for (Choice& choice : choices_) {
        if (choice.terrain == terrain) {
            choice.layer = layer;
            return;
        }
    }

    if (layer == Guid{}) {
        return;
    }

    if (auto added = choices_.TryPushBack({.terrain = terrain, .layer = layer}); !added) {
        Log::Warning(LogTerrainEditor,
                     "The selected edit layer of terrain {Terrain} is not remembered: {Error}",
                     terrain, ErrorCodeName(added.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
