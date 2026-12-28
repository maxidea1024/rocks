#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Edit/TerrainObjectFieldValues.h"

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Edit/TerrainComponentEditData.h>

namespace rocks {

struct TerrainComponentPlacement;
class World;

// 지형에 놓을 component 하나다(Docs/Design/Terrain 9.8.3절). TerrainComponentPlacer가 받아
// component와 충돌 짝을 만든다.
struct TerrainNewComponent {
    IntVec2 key;
    TerrainComponentEditData editData;
    // 옮겨 온 component의 편집 값이다. 새로 만드는 component는 비어 있다(기본값).
    TerrainObjectFieldValues fields{};
    TerrainObjectFieldValues collisionFields{};
    // 옮겨 온 component를 가졌던 proxy다. 새 proxy의 머티리얼이 다르면 이 proxy의 것을 component에
    // 적어 보이는 머티리얼을 지킨다. null이면 보지 않는다.
    ObjectHandle previousProxy{};
    // 만든 component다. 만드는 쪽이 채운다.
    ObjectHandle component{};
    // 앞 proxy에는 구멍 머티리얼이 없어 구멍을 새 proxy의 구멍 머티리얼로 그리게 됐는지다. 구멍을
    // 칠한 component만 참이 된다. 만드는 쪽이 채우고 알림은 부르는 쪽이 한 번 남긴다.
    bool holesTakeNewMaterial = false;
};

// 등록 전 TerrainComponent에 source의 필드 값, 자리, 편집 소스를 넣고 보이는 머티리얼을 지킨다.
// proxy는 이 component를 갖는 Actor다. 편집 소스를 가져간다. 오류는 필드 쓰기,
// TerrainSetupComponent, 머티리얼 복사의 오류다.
Result<void> TerrainFillComponent(World& world, ObjectHandle proxy, ObjectHandle component,
                                  const TerrainComponentPlacement& placement,
                                  TerrainNewComponent& source) noexcept;

// 등록 전 충돌 짝에 source의 필드 값과 자리를 넣는다. 오류는 TerrainFillComponent와 같다.
Result<void> TerrainFillCollision(World& world, ObjectHandle component,
                                  const TerrainComponentPlacement& placement,
                                  const TerrainNewComponent& source) noexcept;

// 등록 전 Actor proxy에 component와 충돌 짝을 더하고 채운다(Actor와 함께 등록된다). 오류는
// World::AddComponent와 위 두 함수의 오류다. 예:
//   auto added = TerrainAddProxyComponent(world, actor, placement, source);
Result<void> TerrainAddProxyComponent(World& world, ObjectHandle proxy,
                                      const TerrainComponentPlacement& placement,
                                      TerrainNewComponent& source) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
