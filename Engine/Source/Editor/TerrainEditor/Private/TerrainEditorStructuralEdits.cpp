#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorStructuralEdits.h"

#include <Core/Containers/Array.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainComponentPrepare.h>
#include <TerrainTools/Edit/TerrainSpawnPrepare.h>
#include <World/World.h>

namespace rocks {

namespace {

// 만들기의 준비 단계다(user는 TerrainSpawnPrepare — SpawnActors 호출 동안 산다).
Result<void> StructuralSpawnPrepare(World& world, ObjectHandle actor, void* user) noexcept {
    return static_cast<TerrainSpawnPrepare*>(user)->Prepare(world, actor);
}

// 더하기의 준비 단계다(user는 TerrainComponentPrepare — AddComponents 호출 동안 산다).
Result<void> StructuralComponentPrepare(World& world, ObjectHandle component, void* user) noexcept {
    return static_cast<TerrainComponentPrepare*>(user)->Prepare(world, component);
}

} // namespace

Result<void> TerrainEditorStructuralEdits::SpawnActors(editor::TransactionHistory& history,
                                                       World& world,
                                                       Span<const TerrainActorSpawn> spawns,
                                                       Span<ObjectHandle> spawned) noexcept {
    Array<editor::ActorSpawn> wrapped(TerrainAllocator());
    if (auto reserved = wrapped.TryReserve(spawns.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainActorSpawn& spawn : spawns) {
        (void)wrapped.TryPushBack(
            editor::ActorSpawn{spawn.type, spawn.params, {&StructuralSpawnPrepare, spawn.prepare}});
    }

    return editor::SpawnActorsRecorded(history, world, wrapped.View(), spawned);
}

Result<void> TerrainEditorStructuralEdits::AddComponents(editor::TransactionHistory& history,
                                                         World& world,
                                                         Span<const TerrainComponentAdd> adds,
                                                         Span<ObjectHandle> added) noexcept {
    Array<editor::ComponentAdd> wrapped(TerrainAllocator());
    if (auto reserved = wrapped.TryReserve(adds.Size()); !reserved) {
        return reserved;
    }

    for (const TerrainComponentAdd& add : adds) {
        (void)wrapped.TryPushBack(
            editor::ComponentAdd{add.actor, add.type, {&StructuralComponentPrepare, add.prepare}});
    }

    return editor::AddComponentsRecorded(history, world, wrapped.View(), added);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
