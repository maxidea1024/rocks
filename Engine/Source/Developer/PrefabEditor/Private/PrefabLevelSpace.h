#pragma once

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace prefab_placement_sync {

// World 좌표 transform을 level의 레벨 좌표로 바꾼다(Docs/Design/Prefab 16.42절 T4 — 배치 기록은
// 레벨 좌표다). 항등 Level이면 그대로다. 오류: level이 이 World의 Level이 아님 StaleHandle.
Result<Transform> ToLevelSpace(World& world, ObjectHandle level,
                               const Transform& transform) noexcept;

} // namespace prefab_placement_sync

} // namespace rocks
