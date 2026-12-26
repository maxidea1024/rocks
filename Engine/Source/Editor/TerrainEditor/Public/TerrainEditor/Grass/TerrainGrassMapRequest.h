#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// component 하나의 grass map을 그려 달라는 요청이다(Docs/Design/Terrain 6.8.2절 "에디터에서
// 만들기"). TerrainGrassMapRenderer::Begin에 준다.
struct TerrainGrassMapRequest {
    ObjectHandle component{};
    // component가 LOD 0에 그리는 소스 머티리얼이다. 그리는 쪽은 저장한 내용의 것을 쓴다.
    AssetId material{};
    // 결과에 담을 weight 평면 수다: 셰이더 출력 GrassWeight0부터 이 수까지다.
    uint32 weightCount = 0;
    // 정점마다 머티리얼이 정한 물리 머티리얼의 번호도 담는다(4.7절).
    bool readsPhysicalMaterial = false;
};

} // namespace rocks
