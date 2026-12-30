// 변경 sink의 기록하지 않는 구조 함수(Docs/Design/Terrain 5.5절 TN2d2a3·8.5절 TN2d3·7.9.3절).
#include "../TerrainToolsLog.h"
#include "TerrainRegistrySubobject.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>

#include <Meta/TypeSchema.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <TerrainTools/Edit/TerrainChangeSink.h>
#include <World/World.h>

namespace rocks {

Result<ObjectHandle> TerrainCreateRegistrySubobject(World& world, ObjectHandle outer, TypeId type,
                                                    StringView name) noexcept {
    // 형이 선언한 subobject도 같은 생성 트랜잭션에서 만든다(UE NewObject 생성자의
    // CreateDefaultSubobject — Strata NewSubobjectRecorded와 같은 결과).
    ObjectAccessScope scope(world.Access());
    ConstructionContext construction(world.Objects(), world.Access());
    auto made = construction.Create<Object>(type, outer, name);
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    ObjectHandle parts[MaxClassSubobjects];
    if (auto declared = construction.CreateDeclaredSubobjects(made.Value(), parts); !declared) {
        return Result<ObjectHandle>::Failure(declared.Error());
    }

    auto committed = construction.Commit();
    if (!committed) {
        return Result<ObjectHandle>::Failure(committed.Error());
    }

    // RootRef를 놓으면 강한 참조가 없다. 조작이 GC 전에 주인 목록에 잇는다(헤더 주석).
    return Result<ObjectHandle>::Success(committed.Value().Handle());
}

Result<ObjectHandle> TerrainChangeSink::CreateSubobject(World& world, ObjectHandle outer,
                                                        TypeId type, StringView name) noexcept {
    return TerrainCreateRegistrySubobject(world, outer, type, name);
}

Result<void> TerrainChangeSink::DestroySubobjects(World& world,
                                                  Span<const ObjectHandle> objects) noexcept {
    for (const ObjectHandle object : objects) {
        if (auto discarded = world.Objects().Discard(world.Access(), object); !discarded) {
            return discarded;
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> TerrainChangeSink::SpawnActor(World& world, TypeId type,
                                                   const SpawnParams& params,
                                                   TerrainSpawnPrepare& prepare) noexcept {
    const TerrainActorSpawn spawn[] = {{type, &params, &prepare}};
    ObjectHandle spawned[1];
    if (auto made = SpawnActors(world, spawn, spawned); !made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    return Result<ObjectHandle>::Success(spawned[0]);
}

Result<void> TerrainChangeSink::SpawnActors(World& world, Span<const TerrainActorSpawn> spawns,
                                            Span<ObjectHandle> spawned) noexcept {
    if (spawns.IsEmpty() || spawns.Size() != spawned.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> done = Result<void>::Success();
    usize count = 0;
    while (count < spawns.Size() && done) {
        const TerrainActorSpawn& spawn = spawns[count];
        auto actor = world.SpawnActorDeferred(spawn.type, *spawn.params);
        if (!actor) {
            done = Result<void>::Failure(actor.Error());
            break;
        }

        spawned[count++] = actor.Value();
        done = spawn.prepare->Prepare(world, actor.Value());
        if (done) {
            done = world.FinishSpawning(actor.Value());
        }
    }

    if (done) {
        return done;
    }

    for (usize index = 0; index < count; ++index) {
        // FinishSpawning 실패는 이미 정리 대기일 수 있다(중복 요청은 성공).
        if (auto destroyed = world.DestroyActor(spawned[index]); !destroyed) {
            Log::Error(LogTerrainTools,
                       "Terrain change sink could not destroy the actor whose spawn failed: "
                       "{Error}",
                       ErrorCodeName(destroyed.Error()));
        }
    }

    for (ObjectHandle& actor : spawned) {
        actor = ObjectHandle{};
    }

    return done;
}

Result<void> TerrainChangeSink::DestroyActor(World& world, ObjectHandle actor) noexcept {
    const ObjectHandle doomed[] = {actor};
    return DestroyActors(world, doomed);
}

Result<void> TerrainChangeSink::DestroyActors(World& world,
                                              Span<const ObjectHandle> actors) noexcept {
    if (actors.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 되돌릴 수 없으므로 없앨 수 있는지 먼저 모두 본다.
    for (const ObjectHandle actor : actors) {
        if (auto state = world.GetActorState(actor); !state) {
            return Result<void>::Failure(state.Error());
        }
    }

    for (const ObjectHandle actor : actors) {
        if (auto destroyed = world.DestroyActor(actor); !destroyed) {
            return destroyed;
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> TerrainChangeSink::AddComponent(World& world, ObjectHandle actor, TypeId type,
                                                     TerrainComponentPrepare& prepare) noexcept {
    const TerrainComponentAdd add[] = {{actor, type, &prepare}};
    ObjectHandle added[1];
    if (auto made = AddComponents(world, add, added); !made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    return Result<ObjectHandle>::Success(added[0]);
}

Result<void> TerrainChangeSink::AddComponents(World& world, Span<const TerrainComponentAdd> adds,
                                              Span<ObjectHandle> added) noexcept {
    if (adds.IsEmpty() || adds.Size() != added.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> done = Result<void>::Success();
    usize count = 0;
    while (count < adds.Size() && done) {
        const TerrainComponentAdd& add = adds[count];
        auto component = world.AddComponentDeferred(add.actor, add.type);
        if (!component) {
            done = Result<void>::Failure(component.Error());
            break;
        }

        added[count++] = component.Value();
        done = add.prepare->Prepare(world, component.Value());
        if (done) {
            done = world.FinishAddingComponent(component.Value());
        }
    }

    if (done) {
        return done;
    }

    for (usize index = 0; index < count; ++index) {
        // 등록 실패는 이미 정리 대기일 수 있다(중복 요청은 성공).
        if (auto destroyed = world.DestroyComponent(added[index]); !destroyed) {
            Log::Error(LogTerrainTools,
                       "Terrain change sink could not destroy the component that could not be "
                       "added: {Error}",
                       ErrorCodeName(destroyed.Error()));
        }
    }

    for (ObjectHandle& component : added) {
        component = ObjectHandle{};
    }

    return done;
}

Result<void> TerrainChangeSink::DestroyComponents(World& world,
                                                  Span<const ObjectHandle> components) noexcept {
    if (auto settles = world.CheckSettle(); !settles) {
        return settles;
    }

    for (const ObjectHandle component : components) {
        if (auto destroyed = world.DestroyComponent(component); !destroyed) {
            return destroyed;
        }
    }

    // 파괴는 요청일 뿐이라 정리까지 해야 색인에서 빠진다.
    return world.Settle();
}

} // namespace rocks
