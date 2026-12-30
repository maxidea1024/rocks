#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 요청 하나의 끝난 결과다(Docs/Design/Terrain 6.8.2절). TerrainGrassMapRenderer::Take가 준다.
struct TerrainGrassMapResult {
    // Begin이 준 번호다.
    uint64 ticket = 0;
    // None이 아니면 그리지 못했고 나머지는 빈 값이다. NotReady는 다시 요청하면 될 수 있는 일이다:
    // 셰이더나 텍스처가 아직 없거나, 그리는 사이에 지형이나 머티리얼이 바뀌었다. Unsupported는
    // 머티리얼이 높이를 옮기지 않고 grass도 물리 머티리얼도 내지 않아 그릴 것이 없다는 뜻이다.
    ErrorCode error = ErrorCode::None;
    // WPO까지 더한 정점 높이다((componentSizeQuads + 1)²개, 행 우선, heightmap과 같은 단위).
    Array<uint16> heights{TerrainAllocator()};
    // weight 평면을 이어 붙인 것이다. 평면 i는 i × 정점 수부터다.
    Array<uint8> weights{TerrainAllocator()};
    // 정점마다 PhysicalMaterial 출력의 번호 + 1이다(0은 없음). 청하지 않았으면 비어 있다.
    Array<uint8> physicalMaterials{TerrainAllocator()};
};

} // namespace rocks
