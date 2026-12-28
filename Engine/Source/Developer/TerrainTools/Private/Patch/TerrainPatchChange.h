#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 패치 하나에 쓸 값이다. 비운 것은 그대로 둔다.
struct TerrainPatchChange {
    // 붙을 지형의 주인 Actor다.
    ObjectHandle terrain{};
    Optional<Guid> editLayer;
    Optional<double> priority;
    // 원 패치에만 쓴다.
    Optional<float> radius;
    Optional<float> falloff;
    Optional<Transform> relativeTransform;
    bool marksPlaced = false;
};

// change의 값을 EditObjects 한 번(출처 Tool)으로 쓴다. 열린 Transaction이 있으면 기록된다. 이미 그
// 값인 필드는 넣지 않고, 쓸 것이 없으면 아무것도 하지 않는다. 오류: 패치를 읽지 못한 오류, 지형을
// 가리키는 참조를 만들지 못한 오류, 원 패치가 아닌데 반지름을 주면 InvalidArgument, EditObjects의
// 오류. 예:
//   TerrainPatchChange change;
//   change.priority = 1001.0;
//   auto written = WriteTerrainPatch(world, patch, change);
Result<void> WriteTerrainPatch(World& world, ObjectHandle patch,
                               const TerrainPatchChange& change) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
