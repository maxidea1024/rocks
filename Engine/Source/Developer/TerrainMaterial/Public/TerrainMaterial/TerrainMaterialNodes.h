#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialNodeModule.h>

// 지형 머티리얼 노드 8개다(Docs/Design/Terrain 14.6.3절, UE Landscape 모듈의
// UMaterialExpressionLandscape*).
namespace rocks {

inline constexpr StringView TerrainLayerBlendNodeType = "Terrain.LayerBlend";
inline constexpr StringView TerrainLayerWeightNodeType = "Terrain.LayerWeight";
inline constexpr StringView TerrainLayerSampleNodeType = "Terrain.LayerSample";
inline constexpr StringView TerrainLayerSwitchNodeType = "Terrain.LayerSwitch";
inline constexpr StringView TerrainVisibilityMaskNodeType = "Terrain.VisibilityMask";
inline constexpr StringView TerrainLayerCoordsNodeType = "Terrain.LayerCoords";
inline constexpr StringView TerrainGrassOutputNodeType = "Terrain.GrassOutput";
inline constexpr StringView TerrainPhysicalMaterialOutputNodeType =
    "Terrain.PhysicalMaterialOutput";

// GrassOutput 하나의 grass 종류 상한이다(UE grass type 상한과 같다).
inline constexpr usize MaxTerrainGrassOutputInputs = 32;
// PhysicalMaterialOutput 하나의 입력 상한이다.
inline constexpr usize MaxTerrainPhysicalMaterialOutputInputs = 16;

// 노드 묶음이다. RegisterMaterialNodes에 넘긴다. 모듈을 올린 프로그램에서는 모듈 객체가 이미
// 등록했으므로 부르지 않는다. 시험은 자기 MaterialNodeLibrary에 등록할 때 쓴다.
//
// 사용 예:
//   auto registered = material::RegisterMaterialNodes(TerrainMaterialNodes(), library);
ROCKS_TERRAINMATERIAL_API material::MaterialNodeModuleDesc
TerrainMaterialNodes(ModuleLease lease = {}) noexcept;

} // namespace rocks
