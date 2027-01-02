#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageBaseRef.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 칸의 바닥 표에서 한 줄이 바뀐 것이다(Docs/Design/Foliage 12.3절). 바닥이 움직이면 그 위의 식생과
// 함께 저장된 변환이 바뀌고, 바닥을 지우면 줄이 빈다. 줄의 번호는 바뀌지 않는다.
struct FoliageBaseChange {
    // FoliageCellComponent와 그 바닥 표의 번호다.
    ObjectHandle cell;
    uint32 base = 0;
    FoliageBaseRef before{FoliageAllocator()};
    FoliageBaseRef after{FoliageAllocator()};
};

// change의 줄을 toBefore면 바꾸기 전으로, 아니면 바꾼 뒤로 적는다. 되돌리기 단계의 일이다. 같은
// 방향을 다시 불러도 된다. 오류(그대로다): 칸이 없음 NotFound·StaleHandle(World::With의 오류), 칸이
// 다른 것으로 바뀌어 번호가 없음 InvalidArgument, 할당 실패.
//
// 사용 예:
//   auto undone = ApplyFoliageBaseChange(world, change, true);
ROCKS_FOLIAGETOOLS_API Result<void>
ApplyFoliageBaseChange(World& world, const FoliageBaseChange& change, bool toBefore) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
