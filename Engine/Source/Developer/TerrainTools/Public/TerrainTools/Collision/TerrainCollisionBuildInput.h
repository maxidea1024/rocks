#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Object/AssetId.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <TerrainTools/Collision/TerrainCollisionLayerWeights.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>

namespace rocks {

// component 하나의 충돌 데이터 만들기 입력이다(Docs/Design/Terrain 4.6절 4).
//
// - texels: component 크기(TerrainComponentTexels::Create(subsectionSizeQuads, numSubsections)).
// - collisionMipLevel·simpleCollisionMipLevel: proxy 저장 값 그대로다(만들기가 clamp한다).
// - heightmapMipChain: 병합 높이·법선으로 만든 component heightmap mip 사슬이다
//   (TerrainRenderData::BuildHeightmapMips 출력 — texels.MipChainByteSize() byte).
// - layers: weightmapLayerAllocations 순서의 칠 layer와 병합 weight 평면이다.
// - defaultPhysicalMaterial: proxy defaultPhysicalMaterial 에셋 id다(빈 id는 엔진 기본).
// - cachedLocalBox: 짝 TerrainComponent의 cachedLocalBox다. map이 높이를 옮기면 옮긴 높이까지
// 세로로
//   넓혀 넣는다.
// - map: 지형 머티리얼이 충돌을 바꾸는 값이다(4.7절 — 짝 편집 소스의 grass.collision, 없으면 null).
//
// 사용 예:
//   TerrainCollisionBuildInput input;
//   input.texels = texels;
//   input.collisionMipLevel = proxy.collisionMipLevel;
//   input.simpleCollisionMipLevel = proxy.simpleCollisionMipLevel;
//   input.heightmapMipChain = chain.View();
//   input.layers = Span<const TerrainCollisionLayerWeights>(layers);
//   input.cachedLocalBox = component.cachedLocalBox;
//   input.map = component.EditData()->grass.collision.Get();
//
// 수명: 사슬·평면·map을 빌려 볼 뿐이다. 만들기 호출이 끝날 때까지 살아 있어야 한다.
struct TerrainCollisionBuildInput {
    TerrainComponentTexels texels;
    int32 collisionMipLevel = 0;
    int32 simpleCollisionMipLevel = 0;
    Span<const uint8> heightmapMipChain;
    Span<const TerrainCollisionLayerWeights> layers;
    AssetId defaultPhysicalMaterial{};
    Box<double> cachedLocalBox{};
    const TerrainCollisionMap* map = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
