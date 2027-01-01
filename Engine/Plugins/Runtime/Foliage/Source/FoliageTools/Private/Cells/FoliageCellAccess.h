#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageChangeSink;
struct FoliageCellKey;
struct FoliageSurfaceBase;
class World;

// 등록된 칸(FoliageCellComponent)을 out 뒤에 붙인다. 오류: World에 식생이 없음 DependencyFailed,
// 할당 실패.
Result<void> CollectFoliageCells(World& world, Array<ObjectHandle>& out) noexcept;

// component가 든 Level이다. sink가 고칠 수 없다고 하거나 고쳐도 저장되지 않는 칸이면 null이다.
ObjectHandle EditableFoliageLevel(World& world, FoliageChangeSink& sink,
                                  ObjectHandle component) noexcept;

// 바닥 base에 놓는 식생이 들어갈 Level이다: 바닥의 Level이고, 바닥이 없으면
// FoliageDefaultLevel이다.
ObjectHandle FoliageLevelFor(World& world, const FoliageSurfaceBase& base) noexcept;

// actors 가운데 key의 칸 Actor다. 여럿이면 entityGuid가 가장 작은 것이고, 없으면 null이다. key의
// Level은 보지 않는다.
ObjectHandle PickFoliageCell(World& world, const FoliageCellKey& key,
                             Span<const ObjectHandle> actors) noexcept;

} // namespace rocks
