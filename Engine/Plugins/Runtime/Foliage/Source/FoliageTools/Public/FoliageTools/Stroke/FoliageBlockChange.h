#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/Cells/FoliageInstanceActor.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 획 하나가 칸의 묶음 하나에서 바꾼 것이다(Docs/Design/Foliage 9.7.3절). 바뀐 식생만 담는다.
struct FoliageBlockChange {
    // FoliageCellComponent와 그 타입 표의 번호다.
    ObjectHandle cell;
    uint32 block = 0;
    // 식생 번호 순이다. after에만 있는 번호는 더한 것, before에만 있는 번호는 지운 것, 둘 다에 있는
    // 번호는 고친 것이다.
    Array<FoliageInstance> before{FoliageAllocator()};
    Array<FoliageInstance> after{FoliageAllocator()};
    // 바뀐 Actor의 줄이다(FoliageCellComponent::SetActors). 식생 번호 순이고 뜻은 위와 같다.
    // Actor를 놓는 타입의 묶음만 쓴다. Actor를 만들고 지우는 것은 FoliageChangeSink가 따로
    // 기록한다.
    Array<FoliageInstanceActor> actorsBefore{FoliageAllocator()};
    Array<FoliageInstanceActor> actorsAfter{FoliageAllocator()};
};

// change의 식생과 Actor의 줄을 toBefore면 바꾸기 전으로, 아니면 바꾼 뒤로 옮긴다. 되돌리기 단계의
// 일이다. 값이 바뀐 식생의 Actor가 World에 있으면 함께 옮긴다. 없는 Actor는 그 Actor의 단계가 제
// 자리에 되살리므로 지나간다. 이미 그 상태인 식생은 그대로 두므로 같은 방향을 다시 불러도 된다.
// 오류: 칸이 없음 NotFound·StaleHandle(World::With의 오류), 칸이 다른 것으로 바뀌어 번호나 바닥이
// 맞지 않음 InvalidArgument, Actor를 옮기지 못함, 할당 실패. 실패하면 일부만 옮겨졌을 수 있고,
// 같은 방향을 다시 부르면 이어서 한다.
//
// 사용 예:
//   auto undone = ApplyFoliageChange(world, change, true);
ROCKS_FOLIAGETOOLS_API Result<void>
ApplyFoliageChange(World& world, const FoliageBlockChange& change, bool toBefore) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
