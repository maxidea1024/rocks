#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Actors/FoliageActorSpawn.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class FoliageChangeSink;
class World;

// 한 번에 기록할 것이다(Docs/Design/Foliage 9.9절). 칸은 이미 바뀐 상태다.
struct FoliageCommit {
    Array<FoliageBlockChange> changes{FoliageAllocator()};
    Array<FoliageActorSpawn> spawns{FoliageAllocator()};
    Array<ObjectHandle> destroyed{FoliageAllocator()};
};

// change의 Actor 줄을 보고 만들 것과 지울 것을 out에 더한다. 새 줄마다 type의 Actor를 만들고,
// 없어진 줄의 Actor를 지운다. 지울 Actor는 바꾸기 전 식생의 자리로 돌려놓아, 되돌렸을 때 그 자리에
// 살아나게 한다. 오류: 할당 실패, 칸이 없음, Actor를 옮기지 못함.
Result<void> AddFoliageActors(World& world, const FoliageBlockChange& change, TypeId type,
                              FoliageCommit& out) noexcept;

// sink에 FoliageChangeSink의 차례로 넘긴다. 실패하면 만든 Actor가 남지 않고, 부른 쪽이 칸을
// 되돌린다. 오류: sink의 오류, 할당 실패.
Result<void> CommitFoliage(World& world, FoliageChangeSink& sink, FoliageCommit&& commit) noexcept;

} // namespace rocks
