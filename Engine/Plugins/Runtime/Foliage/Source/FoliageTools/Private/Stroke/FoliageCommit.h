#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Actors/FoliageActorSpawn.h>
#include <FoliageTools/Stroke/FoliageBaseChange.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class FoliageChangeSink;
class World;

// 지울 Actor 하나다.
struct FoliageActorRemoval {
    Guid entity{};
    ObjectHandle actor;
    // 지우기 전에 돌려놓을 자리다. 되돌렸을 때 그 자리에 살아난다.
    Optional<Transform> place;
};

// 한 번에 기록할 것이다(Docs/Design/Foliage 9.9절). 칸은 이미 바뀐 상태다.
struct FoliageCommit {
    Array<FoliageBlockChange> changes{FoliageAllocator()};
    Array<FoliageBaseChange> bases{FoliageAllocator()};
    Array<FoliageActorSpawn> spawns{FoliageAllocator()};
    Array<FoliageActorRemoval> destroyed{FoliageAllocator()};
};

// change의 Actor 줄을 보고 만들 것과 지울 것을 out에 더한다. 새 줄마다 type의 Actor를 만들고,
// 없어진 줄의 Actor를 지운다. 한 묶음에서 없어진 줄이 다른 묶음의 새 줄이면 그 Actor는 자리를 옮긴
// 것이다. 이것은 change를 모두 더한 뒤 CommitFoliage가 가린다. 오류: 할당 실패, 칸이 없음.
Result<void> AddFoliageActors(World& world, const FoliageBlockChange& change, TypeId type,
                              FoliageCommit& out) noexcept;

// sink에 FoliageChangeSink의 차례로 넘긴다. 다른 묶음으로 옮긴 Actor는 만들지도 지우지도 않고, 지울
// Actor는 바꾸기 전 식생의 자리로 돌려놓는다. 실패하면 만든 Actor가 남지 않고, 부른 쪽이 칸을
// 되돌린다. 오류: sink의 오류, Actor를 옮기지 못함, 할당 실패.
Result<void> CommitFoliage(World& world, FoliageChangeSink& sink, FoliageCommit&& commit) noexcept;

} // namespace rocks
