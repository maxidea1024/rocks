#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>
#include <World/SoftEntityId.h>

namespace rocks {

class World;

// 칸의 볼륨 표에서 한 줄이 바뀐 것이다(Docs/Design/Foliage 13.6절). 볼륨을 지우면 줄이 빈다. 줄의
// 번호는 바뀌지 않는다.
struct FoliageVolumeChange {
    // FoliageCellComponent와 그 볼륨 표의 번호다.
    ObjectHandle cell;
    uint32 volume = 0;
    SoftEntityId before{FoliageAllocator()};
    SoftEntityId after{FoliageAllocator()};
};

// change의 줄을 toBefore면 바꾸기 전으로, 아니면 바꾼 뒤로 적는다. ApplyFoliageBaseChange와 같은
// 규칙이다. 오류(그대로다): 칸이 없음 NotFound·StaleHandle, 번호가 없음 InvalidArgument, 할당 실패.
//
// 사용 예:
//   auto undone = ApplyFoliageVolumeChange(world, change, true);
ROCKS_FOLIAGETOOLS_API Result<void>
ApplyFoliageVolumeChange(World& world, const FoliageVolumeChange& change, bool toBefore) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
