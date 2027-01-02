#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <FoliageTools/Surface/FoliageSurfaceBase.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 땅에서 자리를 찾은 식물 하나다(Docs/Design/Foliage 13.7절). 아직 칸에 넣기 전이다.
struct FoliageSpawnedPlant {
    // 자세와 깃발만 있다. 칸 공간의 자리, 바닥과 볼륨의 번호는 칸을 정한 뒤에 정해진다.
    FoliageInstance plant;
    // 월드의 자리(cm)다. zOffset만큼 띄운 것이다.
    Vec3d position{};
    // 바닥이 든 Level이다. 식생도 이 Level의 칸에 들어간다.
    ObjectHandle level;
    // 바닥을 기억하지 않는 종류면 비어 있다.
    FoliageSurfaceBase base;
    // FoliageSpawnPlan::types의 번호다.
    uint32 type = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
