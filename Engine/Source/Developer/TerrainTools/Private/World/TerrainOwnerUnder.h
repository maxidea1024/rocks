#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainWorldSubsystem;
class World;

// 패치나 스크립트 brush를 붙일 지형을 고른다(Docs/Design/Terrain 15.8절, 18.9절): world 자리
// location 아래에 component가 있는 지형의 주인 Actor, 없으면 색인의 첫 지형이다. level이 null이
// 아니면 그 레벨에 있는 주인만 본다. 지형이 없으면 null이다. 예:
//   const ObjectHandle owner = TerrainOwnerUnder(world, *subsystem, location, level);
ObjectHandle TerrainOwnerUnder(World& world, TerrainWorldSubsystem& subsystem,
                               const Vec3d& location, ObjectHandle level) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
