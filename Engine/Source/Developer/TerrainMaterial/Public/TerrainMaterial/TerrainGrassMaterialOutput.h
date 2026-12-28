#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 머티리얼의 GrassOutput 노드가 내는 grass 하나다(Docs/Design/Terrain 6.8.2절).
//
// 사용 예:
//   for (const TerrainGrassMaterialOutput& output : material.outputs) {
//       ... output.index번 custom 출력의 값이 output.name의 weight다 ...
//   }
struct TerrainGrassMaterialOutput {
    // 비지 않은 이름이다. 대소문자는 노드에 적은 그대로이고 비교는 가리지 않는다(NameKey).
    String name{TerrainAllocator()};
    // 놓을 grass 종류다. 노드에서 정하지 않았으면 null이고 지형의 grassTypeOverrides가 채울 수
    // 있다.
    AssetId grassType{};
    // 셰이더의 custom 출력 번호다(노드 입력의 자리 — 이름이 빈 입력도 자리를 차지한다).
    uint32 index = 0;
};

} // namespace rocks
