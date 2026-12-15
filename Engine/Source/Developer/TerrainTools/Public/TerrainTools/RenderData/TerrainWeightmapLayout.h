#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainWeightmapComponentLayers.h>
#include <TerrainTools/RenderData/TerrainWeightmapComponentLayout.h>
#include <TerrainTools/RenderData/TerrainWeightmapTexture.h>

namespace rocks {

// 한 묶음(region, region이 없으면 지형 전체)의 weightmap channel 배치다(Docs/Design/Terrain 2.4절
// 렌더 데이터 규칙 6 — UE 가져오기 규칙, LandscapeEdit.cpp:3428–3530).
//
// component를 행 우선(cy 바깥, cx 안)으로 돌며, component마다 weight가 하나라도 0이 아닌 칠
// layer를 입력 순서대로 놓는다. 남은 layer 수 r이 4보다 작으면 이미 만든 텍스처 중 (쓴 channel
// 수 + r ≤ 4)이고 만든 component와 격자 거리 제곱이 가장 작은 것(같으면 먼저 만든 것)에 이어
// 넣고, 없거나 r ≥ 4이면 새 텍스처에 min(r, 4)개를 channel 0부터 넣는다. 같은 입력이면 늘 같은
// 배치다(입력 순서와 상관없이 좌표로 순회한다).
//
// 사용 예:
//   auto layout = TerrainWeightmapLayout::Create(texels, inputs.View());
//   if (!layout) { return layout.Error(); }
//   for (const TerrainWeightmapTexture& texture : layout.Value().Textures()) {
//       auto built = TerrainRenderData::BuildWeightmapMips(texels, texture, inputs.View(),
//                                                          chain.View());
//       if (!built) { return built.Error(); }
//   }
//   // component i의 칠 layer 자리: layout.Value().Components()[i].layers
//
// 소유: 배치 표를 Terrain 모듈 할당기(TerrainAllocator)에 둔다. 입력 평면은 Create 안에서만 읽고
// 들고 있지 않는다. 이동만 된다.
class ROCKS_TERRAINTOOLS_API TerrainWeightmapLayout {
public:
    TerrainWeightmapLayout() noexcept = default;
    TerrainWeightmapLayout(TerrainWeightmapLayout&&) noexcept = default;
    TerrainWeightmapLayout& operator=(TerrainWeightmapLayout&&) noexcept = default;
    TerrainWeightmapLayout(const TerrainWeightmapLayout&) = delete;
    TerrainWeightmapLayout& operator=(const TerrainWeightmapLayout&) = delete;

    // components의 배치를 만든다. Components()[i]가 components[i]의 몫이다.
    // texels는 TerrainComponentTexels::Create가 만든 값이어야 한다.
    // 실패: 무효 texels·좌표가 0 – TerrainSizing::MaxComponentsPerSide − 1 밖·같은 좌표 두 번·
    // 평면 길이가 texels.VertexCount()와 다름은 InvalidArgument, 표 할당 실패는 OutOfMemory다.
    //
    // 비용: 텍스처를 고를 때 아직 다 차지 않은 텍스처를 모두 본다(UE와 같은 선형 탐색).
    static Result<TerrainWeightmapLayout>
    Create(const TerrainComponentTexels& texels,
           Span<const TerrainWeightmapComponentLayers> components) noexcept;

    // 묶음 텍스처를 만든 순서로 둔다.
    Span<const TerrainWeightmapTexture> Textures() const noexcept {
        return textures_.View();
    }

    // 입력 component 순서로 둔다.
    Span<const TerrainWeightmapComponentLayout> Components() const noexcept {
        return components_.View();
    }

private:
    Array<TerrainWeightmapTexture> textures_{TerrainAllocator()};
    Array<TerrainWeightmapComponentLayout> components_{TerrainAllocator()};
};

} // namespace rocks
