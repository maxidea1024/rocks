#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Foliage/FoliageSettings.h>
#include <Foliage/FoliageType.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/ObjectHandle.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliageChangeSink;
struct FoliageActorTraits;
class World;

// 액터 식생(FoliageTypeActor)과 그 Actor를 맞추는 일들이다(Docs/Design/Foliage 9.9절). 모두 편집
// World의 게임 스레드에서 부르고 sink에 한 번 기록한다. 바꿀 것이 없으면 기록하지 않는다. 고칠 수
// 없는 레벨(FoliageChangeSink::CanEdit)의 것은 지나간다. 실패하면 아무것도 바뀌지 않는다. 공통
// 오류: World에 FoliageWorldSubsystem이 없음 DependencyFailed, sink의 오류, 할당 실패.

// type으로 놓은 식생을 에셋의 지금 값에 맞춘다: Actor가 없거나 클래스가 다르면 다시 만들고,
// attachToBase가 꺼져 있으면 기억한 바닥을 지운다. staticMeshOnly를 켰으면 Actor를 모두 지운다.
// 다시 만들거나 바닥이나 Actor를 지운 식생의 수를 돌려준다. 오류: 빈 클래스 InvalidArgument.
//
// 사용 예(에셋의 클래스를 바꾼 뒤):
//   auto renewed = RespawnFoliageActors(world, bushRef, FoliageActorTraits::Of(*bushAsset), sink);
ROCKS_FOLIAGETOOLS_API Result<usize> RespawnFoliageActors(World& world,
                                                          const SoftObjectRef<FoliageType>& type,
                                                          const FoliageActorTraits& traits,
                                                          FoliageChangeSink& sink) noexcept;

// 위의 함수가 다시 만들거나 바닥이나 Actor를 지울 식생의 수다. 아무것도 바꾸지 않는다. 고칠 수
// 없는 레벨의 것도 센다. 오류: 빈 클래스 InvalidArgument, World에 식생이 없음 DependencyFailed,
// 할당 실패.
ROCKS_FOLIAGETOOLS_API Result<usize>
CountStaleFoliageActors(World& world, const SoftObjectRef<FoliageType>& type,
                        const FoliageActorTraits& traits) noexcept;

// keys의 식생을 지우고 그 Actor를 보통 Actor로 남긴다(UE Exclude Actors). Actor가 없는 식생은
// 그대로 둔다. 뺀 수를 돌려준다.
ROCKS_FOLIAGETOOLS_API Result<usize> ExcludeFoliageActors(World& world,
                                                          Span<const FoliageInstanceKey> keys,
                                                          FoliageChangeSink& sink) noexcept;

// 레벨에 놓인 actors를 type의 식생으로 넣는다(UE Include Actors). Actor는 그대로다. 클래스가
// traits.actorClass와 다르거나, 이미 식생이거나, 저장하지 않거나, 뿌리가 없는 것은 지나간다. 칸은
// Actor의 Level, 스트리밍 격자, 월드 층을 따른다. gridSize는 칸의 크기다. 넣은 수를 돌려준다. 오류:
// 빈 참조, 빈 클래스, staticMeshOnly, 범위 밖의 gridSize InvalidArgument.
ROCKS_FOLIAGETOOLS_API Result<usize>
IncludeFoliageActors(World& world, Span<const ObjectHandle> actors,
                     const SoftObjectRef<FoliageType>& type, const FoliageActorTraits& traits,
                     FoliageChangeSink& sink,
                     int32 gridSize = FoliageSettings::DefaultGridSize) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
