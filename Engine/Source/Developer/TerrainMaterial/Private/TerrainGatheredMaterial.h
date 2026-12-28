#pragma once

#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialStaticVariantInputs.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class Material;

// 지형 머티리얼 하나와 그것이 쓰는 그래프다(Docs/Design/Terrain 6.8.2절과 7.9.6절).
// WithTerrainMaterial이 채워 준다.
struct TerrainGatheredMaterial {
    // 부모 사슬 끝의 머티리얼이다. WithTerrainMaterial의 visit 안에서만 유효하다.
    const Material* root = nullptr;
    // 사슬을 합친 값이다. 머티리얼 자신이면 root만 있고 나머지는 빈 값이다.
    MaterialStaticVariantInputs inputs{TerrainAllocator()};
    // 루트 그래프가 쓰는 함수와 instance가 덮은 머티리얼 layer 함수의 그래프다.
    MaterialCookSources sources{TerrainAllocator()};
};

} // namespace rocks
