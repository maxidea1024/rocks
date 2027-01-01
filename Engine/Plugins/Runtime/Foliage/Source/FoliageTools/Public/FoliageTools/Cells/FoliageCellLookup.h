#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Foliage/FoliageSettings.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>

namespace rocks {

// 새 식생을 받을 칸을 정하는 값이다(Docs/Design/Foliage 8.4절). 스트리밍 값이 다른 식생은 함께
// 읽히고 내려갈 수 없으므로 같은 자리라도 칸이 다르다.
struct FoliageCellKey {
    // 칸 Actor를 둘 Level이다. null이면 FoliageDefaultLevel이다.
    ObjectHandle level;
    IntVec2 cell{};
    int32 gridSize = FoliageSettings::DefaultGridSize;
    // 월드 스트리밍 격자의 이름이다(Actor::RuntimeGrid). World의 NamePool 토큰이다.
    Name runtimeGrid;
    // 월드 층 에셋이다(Actor::WorldLayers). 순서는 보지 않는다.
    Span<const SoftObjectRef<Object>> worldLayers;
};

// 레벨을 따로 정하지 않은 식생을 둘 Level이다. 주 Level이고, 주 Level이 없는 World면 영구
// Level이다. 편집기가 연 레벨은 주 Level이고 그때 영구 Level은 저장되지 않으므로, 영구 Level을 바로
// 쓰면 안 된다.
//
// 사용 예:
//   if (level == FoliageDefaultLevel(world)) { ... }
ROCKS_FOLIAGETOOLS_API ObjectHandle FoliageDefaultLevel(const World& world) noexcept;

// key에 맞고 제자리에 있는 칸 Actor(FoliageCellActor)를 찾는다. 복제나 레벨 합치기로 여럿이면
// entityGuid가 가장 작은 것이라 언제 불러도 같다. 없으면 null이다. 저장하지 않는 Actor와 prefab이
// 만든 Actor는 보지 않는다. 오류: 살아 있는 Level이 아님(World::With의 오류), 할당 실패.
//
// 사용 예:
//   FoliageCellKey key;
//   key.level = level;
//   key.cell = cell.Value();
//   auto actor = FindFoliageCell(world, key);
ROCKS_FOLIAGETOOLS_API Result<ObjectHandle> FindFoliageCell(World& world,
                                                            const FoliageCellKey& key) noexcept;

// key의 칸을 만들 값이다. 만드는 쪽(FoliageChangeSink)이 이 값으로 FoliageCellActor를 미뤄 만들고
// PrepareFoliageCell로 채운 뒤 끝낸다. 이미 있는지는 보지 않는다. 오류: gridSize가 설정의 범위
// 밖이면 InvalidArgument.
//
// 사용 예:
//   auto params = FoliageCellSpawnParams(world, key);
//   auto actor = world.SpawnActorDeferred<FoliageCellActor>(params.Value());
//   auto filled = PrepareFoliageCell(world, actor.Value(), key);
//   auto finished = world.FinishSpawning(actor.Value());
ROCKS_FOLIAGETOOLS_API Result<SpawnParams>
FoliageCellSpawnParams(World& world, const FoliageCellKey& key) noexcept;
ROCKS_FOLIAGETOOLS_API Result<void> PrepareFoliageCell(World& world, ObjectHandle actor,
                                                       const FoliageCellKey& key) noexcept;

// 위의 셋을 차례로 한다. 기록하지 않는다. 오류: 위의 오류, Spawn의 오류(만든 것은 지운다).
ROCKS_FOLIAGETOOLS_API Result<ObjectHandle> SpawnFoliageCell(World& world,
                                                             const FoliageCellKey& key) noexcept;

// FindFoliageCell로 찾고, 없으면 칸의 가운데에 새로 만든다. 편집 World에서 부른다. 오류:
// FindFoliageCell의 오류, gridSize가 설정의 범위 밖 InvalidArgument, Spawn의 오류.
ROCKS_FOLIAGETOOLS_API Result<ObjectHandle>
FindOrCreateFoliageCell(World& world, const FoliageCellKey& key) noexcept;

} // namespace rocks
