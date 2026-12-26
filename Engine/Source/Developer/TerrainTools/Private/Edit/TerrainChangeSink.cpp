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
    auto spawned = world.SpawnActorDeferred(type, params);
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actor = spawned.Value();
    auto prepared = prepare.Prepare(world, actor);
    if (prepared) {
        prepared = world.FinishSpawning(actor);
    }

    if (!prepared) {
        // FinishSpawning 실패는 이미 정리 대기일 수 있다(중복 요청은 성공).
        if (auto destroyed = world.DestroyActor(actor); !destroyed) {
            Log::Error(LogTerrainTools,
                       "Terrain change sink could not destroy the actor whose spawn failed: "
                       "{Error}",
                       ErrorCodeName(destroyed.Error()));
        }

        return Result<ObjectHandle>::Failure(prepared.Error());
    }

    return spawned;
}

Result<void> TerrainChangeSink::DestroyActor(World& world, ObjectHandle actor) noexcept {
    return world.DestroyActor(actor);
}

Result<ObjectHandle> TerrainChangeSink::AddComponent(World& world, ObjectHandle actor, TypeId type,
                                                     TerrainComponentPrepare& prepare) noexcept {
    auto added = world.AddComponentDeferred(actor, type);
    if (!added) {
        return added;
    }

    const ObjectHandle component = added.Value();
    auto prepared = prepare.Prepare(world, component);
    if (prepared) {
        prepared = world.FinishAddingComponent(component);
    }

    if (!prepared) {
        // 등록 실패는 이미 정리 대기일 수 있다(중복 요청은 성공).
        if (auto destroyed = world.DestroyComponent(component); !destroyed) {
            Log::Error(LogTerrainTools,
                       "Terrain change sink could not destroy the component that could not be "
                       "added: {Error}",
                       ErrorCodeName(destroyed.Error()));
        }

        return Result<ObjectHandle>::Failure(prepared.Error());
    }

    return added;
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
