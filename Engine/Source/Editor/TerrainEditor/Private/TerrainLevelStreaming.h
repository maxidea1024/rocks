#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// level이 월드 스트리밍을 켠 레벨인지다(Docs/Design/Terrain 9.8.5절 — UE
// UWorld::IsPartitionedWorld). 설정이 없는 레벨은 켜지 않은 것이다.
//
// 사용 예: const bool isStreaming = IsStreamingTerrainLevel(world, world.PersistentLevel());
bool IsStreamingTerrainLevel(World& world, ObjectHandle level) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
