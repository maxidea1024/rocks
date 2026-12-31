#pragma once

#include <Core/Containers/Array.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Grass/TerrainGrassRules.h>
#include <Terrain/Render/TerrainPerQualityFloat.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Lights/LightingChannels.h>

namespace rocks {

// grass 종류 에셋의 variety 하나를 World 쪽에 옮긴 값이다(Docs/Design/Terrain 6.8.4절). 뜻은
// TerrainGrassVariety의 같은 필드와 같다.
struct TerrainGrassVarietyValues {
    SoftObjectRef<StaticMesh> mesh{TerrainAllocator()};
    Array<SoftObjectRef<MaterialBase>> overrideMaterials{TerrainAllocator()};
    TerrainPerQualityFloat density{TerrainAllocator()};
    TerrainPerQualityFloat startCullDistance{TerrainAllocator()};
    TerrainPerQualityFloat endCullDistance{TerrainAllocator()};
    TerrainGrassRules rules;
    int32 minLod = -1;
    int32 worldPositionOffsetDisableDistance = 0;
    LightingChannels lightingChannels{};
    bool receivesDecals = true;
    bool affectDistanceFieldLighting = false;
    bool castDynamicShadow = true;
    bool castContactShadow = true;
};

} // namespace rocks
