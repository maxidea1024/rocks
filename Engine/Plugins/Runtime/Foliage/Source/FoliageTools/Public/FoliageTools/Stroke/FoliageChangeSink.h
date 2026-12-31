#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <FoliageTools/Actors/FoliageActorSpawn.h>
#include <FoliageTools/Stroke/FoliageBaseChange.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct FoliageCellKey;

// 획(FoliageStroke)이 바꾼 것을 받는 쪽이다(Docs/Design/Foliage 9.2절, 9.7.3절). 에디터는
// Transaction에 되돌리기 단계를 쌓는 sink를, 명령과 시험은 FoliageDirectSink를 넘긴다. 그래서
// FoliageTools가 Editor 모듈에 의존하지 않는다.
//
// 획은 인스턴스를 바로 고치고, 기록은 끝날 때 한 번 한다. 차례는 Prepare, SpawnActors,
// DestroyActors, Record다. 가운데 둘은 액터 식생(FoliageTypeActor)에만 있다. 하나라도 실패하면
// Discard를 부르고 획이 고친 것을 스스로 되돌리므로, 기록 없이 바뀐 것이 남지 않는다.
//
// 수명: 획이 사는 동안 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageChangeSink {
public:
    virtual ~FoliageChangeSink() = default;

    // 획을 시작할 때의 Transaction이 아직 열려 있는지다. 획이 고치기 전마다 묻는다. 실패하면 획은
    // 고친 것을 되돌리고 그 오류로 끝난다.
    virtual Result<void> CheckRecording() noexcept = 0;

    // level에 놓거나 지워도 되는지다. 읽기 전용 레벨이면 거짓이다.
    virtual bool CanEdit(World& world, ObjectHandle level) noexcept = 0;

    // key의 칸 Actor를 만든다(FoliageCellSpawnParams, PrepareFoliageCell). 되돌리기가 있는 sink는
    // 생성을 기록한다. 오류: SpawnFoliageCell의 오류.
    virtual Result<ObjectHandle> SpawnCell(World& world, const FoliageCellKey& key) noexcept = 0;

    // 취소한 획이 SpawnCell과 SpawnActors로 만든 actors를 지우고, Prepare한 것이 있으면 버린다.
    // 이미 없는 Actor는 건너뛴다. actors가 비어 있어도 부른다.
    virtual void Discard(World& world, Span<const ObjectHandle> actors) noexcept = 0;

    // 끝난 획의 기록을 넘긴다. bases는 바닥 표에서 바뀐 줄이고, 바닥을 따라간 때(12.3절)에만 있다.
    // 뒤의 Record가 실패할 수 없도록 여기서 단계를 다 만들고 자리를 잡는다. 인스턴스와 바닥은 이미
    // after의 상태다. 오류를 주면 아무것도 기록하지 않아야 한다.
    virtual Result<void> Prepare(World& world, Array<FoliageBlockChange>&& changes,
                                 Array<FoliageBaseChange>&& bases) noexcept = 0;

    // spawns의 Actor를 모두 만든다(PrepareFoliageActor를 거친다). 칸의 표는 이미 그 entityGuid를
    // 가리킨다. 오류를 주면 하나도 남기지 않아야 한다. 되돌리기가 있는 sink는 한 단계로 기록한다.
    virtual Result<void> SpawnActors(World& world,
                                     Span<const FoliageActorSpawn> spawns) noexcept = 0;

    // 칸의 표에서 이미 뺀 actors를 지운다. 오류를 주면 하나도 지우지 않아야 한다. 되돌리기가 있는
    // sink는 한 단계로 기록해, 되돌리면 같은 handle로 살아나게 한다.
    virtual Result<void> DestroyActors(World& world, Span<const ObjectHandle> actors) noexcept = 0;

    // Prepare한 것을 기록한다.
    virtual void Record(World& world) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
