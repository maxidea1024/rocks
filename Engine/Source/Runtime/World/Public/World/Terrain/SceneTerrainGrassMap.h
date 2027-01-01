#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 지형 component의 머티리얼에서 무엇을 읽는지다(RenderTerrainScene::RequestGrassMap). 높이는 언제나
// 읽는다.
struct SceneTerrainGrassMapRequest {
    // GrassWeight 출력 0부터 읽을 수다(render::TerrainGrassMapMaxWeights까지, 0이면 읽지 않는다).
    uint32 weightCount = 0;
    // 정점마다 가장 큰 PhysicalMaterial 출력의 번호도 읽는다.
    bool readsPhysicalMaterial = false;
};

// 지형 component 하나의 머티리얼을 정점마다 그려 읽은 결과다(Docs/Design/Renderer 55.7절 TNR10 —
// RenderTerrainScene::TakeGrassMap).
struct SceneTerrainGrassMap {
    explicit SceneTerrainGrassMap(Allocator& allocator) noexcept
        : heights(allocator), weights(allocator), physicalMaterials(allocator) {
    }

    // RequestGrassMap이 준 번호다.
    uint32 request = 0;
    // None이 아니면 그리지 못했고 세 배열은 비어 있다. NotReady는 다시 요청하면 될 수 있다: 값이나
    // 머티리얼이 아직 렌더러에 없거나, 요청한 뒤에 바뀌었거나, 렌더 연결이나 장치를 잃었다(잃은
    // 동안에는 다시 요청해도 같다). Unsupported는 읽기가 끝난 머티리얼에 grass 출력도 물리 머티리얼
    // 출력도 World Position Offset도 없다는 뜻이다.
    ErrorCode error = ErrorCode::None;
    // WPO까지 더한 정점 높이다(한 변의 정점 수의 제곱 개, 행 우선, heightmap과 같은 단위).
    Array<uint16> heights;
    // weight 평면을 이어 붙인 것이다. 평면 i(머티리얼 출력 GrassWeight i)는 i × 정점 수부터다.
    Array<uint8> weights;
    // 정점마다 가장 큰 PhysicalMaterial 출력의 번호 + 1이다(0은 없음). 요청하지 않았으면 비어 있다.
    Array<uint8> physicalMaterials;
};

} // namespace rocks
