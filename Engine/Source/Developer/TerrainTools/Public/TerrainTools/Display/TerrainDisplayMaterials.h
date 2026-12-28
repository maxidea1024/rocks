#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <TerrainTools/Display/TerrainDisplayMaterial.h>

namespace rocks {

// 편집 표시 머티리얼 하나의 에셋과 파라미터 이름이다(Docs/Design/Terrain 7.8.3절·7.8.5절). 이름의
// 순서가 표시 코드가 값을 넣는 순서다. 원본은 Engine/SourceArt/Editor/Terrain이고 make_terrain_
// editor.py가 만든다.
struct TerrainDisplayMaterialInfo {
    AssetId asset;
    // 오류 문구와 시험에 쓰는 에셋 경로다.
    StringView path;
    Span<const StringView> vectors;
    Span<const StringView> scalars;
    Span<const StringView> textures;
};

// 편집 표시의 머티리얼과 색이다. 시험과 Sandbox 장면이 기대값을 여기서 읽는다.
//
// 사용 예:
//   const TerrainDisplayMaterialInfo& brush =
//       TerrainDisplayMaterials::Info(TerrainDisplayMaterial::Brush);
struct ROCKS_TERRAINTOOLS_API TerrainDisplayMaterials {
    // Layer Usage가 한 component에 보이는 색 수다(M_TerrainLayerUsage의 Color0–Color15).
    static constexpr usize MaxUsageColors = 16;
    // LOD 보기의 색 수다. 지형 LOD는 8개를 넘지 않는다.
    static constexpr usize LodColorCount = 8;

    // material은 Count가 아니어야 한다(계약).
    static const TerrainDisplayMaterialInfo& Info(TerrainDisplayMaterial material) noexcept;

    // 칠 layer가 layerCount개인 component의 Layer Density 색이다(UE ShaderComplexityColors의
    // min(수, 9) − 1번째, 0이면 검정).
    static LinearColor DensityColor(usize layerCount) noexcept;

    // LOD 보기의 색이다(UE GetColorForLod). forced는 그 component가 LOD를 고정했는지다. lod는
    // LodColorCount보다 작아야 한다(계약).
    static LinearColor LodColor(usize lod, bool forced) noexcept;

    // component 붓이 가리키는 component의 색이다. 칠할 수 없으면 빨간색이다.
    static LinearColor ComponentBrushColor(bool canPaint) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
