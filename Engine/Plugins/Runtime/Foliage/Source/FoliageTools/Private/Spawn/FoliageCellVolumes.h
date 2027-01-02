#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 칸(FoliageCellComponent)의 볼륨 표를 푼다(Docs/Design/Foliage 13.6절). out은 줄마다 하나이고,
// 빈 줄이나 찾을 수 없는 볼륨은 null이다. 오류: 없는 칸, 할당 실패.
Result<void> ResolveFoliageCellVolumes(World& world, ObjectHandle cell,
                                       Array<ObjectHandle>& out) noexcept;

// actor가 살아 있는 FoliageVolume인지다. 지우기를 기다리는 것도 참이다.
bool IsFoliageVolume(World& world, ObjectHandle actor) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
