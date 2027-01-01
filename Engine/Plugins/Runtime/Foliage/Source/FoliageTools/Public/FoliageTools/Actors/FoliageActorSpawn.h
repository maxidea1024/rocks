#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>
#include <World/World.h>

namespace rocks {

// 식생으로 놓을 Actor 하나다(Docs/Design/Foliage 9.9절). FoliageTools가 채워 FoliageChangeSink에
// 넘긴다.
struct FoliageActorSpawn {
    // Actor의 클래스다.
    TypeId type{};
    // 자리, Level, entityGuid가 든 값이다. 칸의 표가 이미 이 entityGuid를 가리키므로 그대로 쓴다.
    SpawnParams params;
    // 스트리밍 격자와 월드 층을 물려줄 칸 Actor다.
    ObjectHandle cell;
};

// 미뤄 만든 actor에 cell의 스트리밍 격자와 월드 층을 옮긴다. 식생과 그 칸이 함께 올라오고
// 내려가게 한다. 기록하는 sink가 FinishSpawning 전에 부른다. 오류: World::With의 오류, 할당 실패.
//
// 사용 예:
//   auto actor = world.SpawnActorDeferred(spawn.type, spawn.params);
//   auto filled = PrepareFoliageActor(world, actor.Value(), spawn.cell);
//   auto finished = world.FinishSpawning(actor.Value());
ROCKS_FOLIAGETOOLS_API Result<void> PrepareFoliageActor(World& world, ObjectHandle actor,
                                                        ObjectHandle cell) noexcept;

// 위의 셋을 차례로 한다. 기록하지 않는다. 오류: 위의 오류, Spawn의 오류(만든 것은 지운다).
ROCKS_FOLIAGETOOLS_API Result<ObjectHandle>
SpawnFoliageActor(World& world, const FoliageActorSpawn& spawn) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
