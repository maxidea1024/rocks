#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainNewLayer.h"

#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainAlphamapType.h>
#include <TerrainTools/World/TerrainCreateParams.h>

namespace rocks {

// New 도구의 Create가 만들 지형이다(Docs/Design/Terrain 8.10.6절 TN8e3). 누를 때의 것과 파일을 다
// 읽은 때의 것을 견주어, 그동안 달라졌으면 만들지 않는다.
//
// 사용 예:
//   if (!(now == pressed)) { ... 알리고 멈춘다 ... }
struct TerrainNewCreatePlan {
    // TerrainNewCreate::MakeParams와, region 격자는 편집 모드가 채운다. 표시 이름과 레벨, 칠
    // layer는 비어 있다.
    TerrainCreateParams params;
    TerrainAlphamapType alphamapType = TerrainAlphamapType::Additive;
    // 머티리얼의 칠 layer마다 하나다. 파일을 정하지 않은 것도 있다.
    Array<TerrainNewLayer> rows{TerrainAllocator()};

    // params에서는 위의 채운 것만 견준다.
    friend bool operator==(const TerrainNewCreatePlan& left,
                           const TerrainNewCreatePlan& right) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
