#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 화면의 인스턴스가 어느 칸의 어느 식생인지다(FoliageWorldSubsystem::FindInstance).
struct FoliageInstancePlace {
    // FoliageCellComponent다.
    ObjectHandle cell;
    // 칸의 타입 표(FoliageCellComponent::Types)의 번호다.
    uint32 block = 0;
    // 묶음 안의 번호다. 편집 데이터에서는 FoliageEditBlock::instances의 자리다.
    uint32 index = 0;
    // 식생 번호(FoliageInstance::id)다. 쿠킹한 게임에는 없으므로 0이다.
    uint32 id = 0;
};

} // namespace rocks
