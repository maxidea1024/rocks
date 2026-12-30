#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>
#include <Terrain/Polyte/TerrainPolyteSource.h>

namespace rocks {

class MeshSource;

// Polyte 묶음 하나의 삼각형을 편집 소스에서 만든다(Docs/Design/Terrain 16.4절 — UE
// ALandscapeProxy::ExportToRawMeshDataCopy). World를 보지 않으며 같은 입력이면 결과가 같다.
//
// 좌표는 묶음의 원점(TerrainPolyteGroups::OriginQuads)에서 센 지형 로컬 좌표다. 수평은 quad,
// 높이는 TerrainHeightCodec의 로컬 단위다.
//
// 사용 예:
//   MeshSource mesh(allocator);
//   if (auto built = TerrainPolyteMesh::Build(recipe.settings, sources.View(), mesh); !built) {
//       return built;
//   }
struct ROCKS_TERRAINTOOLS_API TerrainPolyteMesh {
    // UV 채널이다. 앞의 셋은 정점 입력 `Terrain`의 채널과 값이 같다.
    static constexpr uint32 LayerUvChannel = 0;
    static constexpr uint32 LayerXzUvChannel = 1;
    static constexpr uint32 LayerYzUvChannel = 2;
    // component의 weightmap 자리 안의 정규 좌표(0–1)다. 텍스처의 배치는 머티리얼이 곱하고 더한다.
    static constexpr uint32 WeightmapUvChannel = 3;
    static constexpr uint32 UvChannelCount = 4;

    // 묶음에 삼각형이 하나라도 생기는지다. 거짓이면 묶음을 두지 않는다. 구멍은 settings의 LOD에서
    // 본다: LOD 0에 남은 작은 조각이 낮은 LOD에서는 없어질 수 있다.
    //
    // 오류: ValidateTerrainPolyteSources의 오류, 할당 실패.
    static Result<bool> HasSurface(const TerrainPolyteSettings& settings,
                                   Span<const TerrainPolyteSource> sources) noexcept;

    // mesh를 채운다. 다각형 묶음(섹션)의 번호는 sources의 번호이고 머티리얼 슬롯 이름은
    // SlotName이다. 구멍뿐인 component도 빈 묶음을 갖는다. 법선과 tangent는 채운 값을 그대로 써야
    // 한다(다시 계산하면 묶음 사이에 이음매가 보인다). 임시 메모리도 mesh의 할당기를 쓴다.
    //
    // 오류(mesh는 채우던 중일 수 있으므로 버린다): 비어 있지 않은 mesh InvalidArgument,
    // ValidateTerrainPolyteSources의 오류, 할당 실패.
    static Result<void> Build(const TerrainPolyteSettings& settings,
                              Span<const TerrainPolyteSource> sources, MeshSource& mesh) noexcept;

    // component의 머티리얼 슬롯 이름이다. out의 앞 내용은 버린다. 오류(out 그대로): 할당 실패.
    //
    // 예: SlotName({-1, 3}, out) == "Component_-1_3".
    static Result<void> SlotName(IntVec2 cell, String& out) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
