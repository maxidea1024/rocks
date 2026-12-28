#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Patch/TerrainPatchUvMapping.h>

namespace rocks {

class TerrainPaintLayerSource;
class World;
struct TerrainPatch;

// 패치 하나가 놓일 땅에서 읽을 것이다.
struct TerrainPatchBaseRequest {
    // 읽는 패치다. layer, priority, key, levelInstance만 읽는다.
    const TerrainPatch& place;
    // 정점 → 텍스처 uv와 텍스처의 크기다. texel의 가운데를 읽는다.
    TerrainPatchUvMapping uv;
    IntVec2 size;
    bool readsHeights = false;
    // 읽을 칠 layer다. 비었으면 weight를 병합하지 않는다.
    Span<const AssetId> paintLayers;
};

// 읽은 땅이다. 값은 위 줄부터 size.x × size.y개다.
struct TerrainPatchBase {
    // heightmap 값(0–65535)을 bilinear로 섞은 것이다. 읽지 않았으면 비었다.
    Array<float> heights{TerrainAllocator()};
    // paintLayers 순서의 weight다.
    Array<Array<uint8>> weights{TerrainAllocator()};
    // 빈 칸에 놓여 가까운 땅을 읽은 texel의 수다.
    usize outsideCount = 0;
};

// place의 패치를 섞기 바로 전의 땅을 texel마다 읽는다(Docs/Design/Terrain 15.9절 — UE는 edit layer
// 렌더 도중의 결과를 읽는다): 아래의 edit layer 전부와 같은 layer에서 앞선 패치다. World를 바꾸지
// 않는다. 게임 스레드 전용이고 한 번에 끝낸다. 비용은 texel이 놓인 component의 병합과 텍스처
// 넓이다.
//
// 오류: 지형의 묶음을 열지 못한 오류, place의 layer가 없거나 지형에 component가 없으면 NotFound,
// 앞선 패치의 텍스처를 읽지 못한 오류, 칠 layer의 섞기 값을 찾지 못한 오류, 할당 실패.
Result<TerrainPatchBase> ReadTerrainPatchBase(World& world, const Guid& terrainGuid,
                                              const TerrainPatchBaseRequest& request,
                                              TerrainPaintLayerSource& paintLayers) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
