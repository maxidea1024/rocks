#pragma once

#include <Meta/TypeSchema.h>

namespace rocks {

struct SpawnParams;
class TerrainSpawnPrepare;

// TerrainChangeSink::SpawnActors가 만드는 Actor 하나다(Docs/Design/Terrain 9.8.3절). params와
// prepare는 호출 동안 산다.
struct TerrainActorSpawn {
    TypeId type{};
    const SpawnParams* params = nullptr;
    TerrainSpawnPrepare* prepare = nullptr;
};

} // namespace rocks
