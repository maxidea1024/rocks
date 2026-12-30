#pragma once

#include "MountainLayer.h"

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace sandbox::mountain {

// 산맥 장면이 쓰는 에셋이다(TestContentTerrain/Content/Terrain — id는
// Sources/Terrain/make_terrain.py가 정한다).

// 네 layer를 높이로 섞는 지형 머티리얼이다(M_TerrainMountain).
inline constexpr rocks::AssetId MountainTerrainMaterial{
    rocks::Guid{0x02a50e13ea8b5ea0ull, 0xa91e6726f9502cceull}};
// 지형을 감싼 상자에 입혀 틈을 찾는 진한 자홍 머티리얼이다(M_TerrainGap, 양면).
inline constexpr rocks::AssetId MountainGapMaterial{
    rocks::Guid{0xb00ff9f39c205f6aull, 0x9a80ede6b801230bull}};

// MountainLayer 번호마다 layer info 에셋과 그 이름이다(LI_Grass, LI_Scree, LI_Rock, LI_Snow).
inline constexpr rocks::AssetId MountainLayerInfos[MountainLayerCount] = {
    rocks::AssetId{rocks::Guid{0x0b79dcc2d20b5b92ull, 0xbeda25b9203c4318ull}},
    rocks::AssetId{rocks::Guid{0x913dfeddc8ac564cull, 0x97832b3a15f107fcull}},
    rocks::AssetId{rocks::Guid{0x6ce62c3e7f4359b3ull, 0xa8496ec170f116f3ull}},
    rocks::AssetId{rocks::Guid{0x093c0116509c5593ull, 0x920ab66f86f7c9f0ull}},
};
inline constexpr rocks::StringView MountainLayerNames[MountainLayerCount] = {"Grass", "Scree",
                                                                             "Rock", "Snow"};

} // namespace sandbox::mountain
