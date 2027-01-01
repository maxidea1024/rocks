#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FoliageSurfaceBase;
class World;

// cell(FoliageCellComponent)의 바닥 표에서 base의 번호를 찾고, 없으면 더한다. base가 비었으면
// FoliageInstance::NoBase다. level은 칸 Actor의 Level이다. 오류: MakeFoliageBaseRef와
// FoliageCellComponent::FindOrAddBase의 오류, 칸이 없음.
Result<uint32> FindOrAddFoliageBase(World& world, ObjectHandle cell, ObjectHandle level,
                                    const FoliageSurfaceBase& base) noexcept;

} // namespace rocks
