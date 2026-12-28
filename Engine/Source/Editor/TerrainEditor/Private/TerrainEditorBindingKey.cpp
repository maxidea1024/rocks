// 지형에 붙는 것을 다시 살필 때를 정하는 값(Docs/Design/Terrain 15.11절, 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorBindingKey.h"

#include <Core/Hash/TypeHash.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

uint64 TerrainEditorBindingKey(World& world, uint64 serial) noexcept {
    const auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr) {
        return 0;
    }

    uint64 key = MixHash(serial);
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const ObjectHandle owner = subsystem->InfoAt(index).Owner();
        key = HashCombine(key, Hash<ObjectHandle>{}(owner));
        // 주인이 로드되지 않은 지형은 layer가 없다. layer의 GUID와 종류는 바뀌지 않는다.
        (void)world.With<Terrain>(owner, [&key](Terrain& terrain) noexcept {
            for (usize layer = 0; layer < terrain.editLayers.Size(); ++layer) {
                key = HashCombine(key, Hash<ObjectHandle>{}(terrain.editLayers[layer]));
            }
        });
    }

    return key;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
