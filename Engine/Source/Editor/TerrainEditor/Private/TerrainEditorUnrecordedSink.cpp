#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorStructuralEdits.h"
#include "TerrainEditorUnrecordedSink.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> UnrecordedSinkRefuseValues() noexcept {
    Log::Error(LogTerrainEditor,
               "Terrain values were not changed: this update cannot be undone, so it may only "
               "create and destroy objects");
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace

Result<void> TerrainEditorUnrecordedSink::Check(const World& world) const noexcept {
    if (&world == &world_ && history_.IsUnrecordedOpen()) {
        return Result<void>::Success();
    }

    Log::Error(LogTerrainEditor,
               "Terrain objects were not changed: no unrecorded edit scope is open for their "
               "world");
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> TerrainEditorUnrecordedSink::RecordChange(const TerrainChangeRecord& change) noexcept {
    (void)change;
    return UnrecordedSinkRefuseValues();
}

Result<void>
TerrainEditorUnrecordedSink::RecordLayerEntry(const TerrainLayerEntryRecord& entry) noexcept {
    (void)entry;
    return UnrecordedSinkRefuseValues();
}

Result<void>
TerrainEditorUnrecordedSink::RecordWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept {
    (void)plane;
    return UnrecordedSinkRefuseValues();
}

Result<ObjectHandle> TerrainEditorUnrecordedSink::CreateSubobject(World& world, ObjectHandle outer,
                                                                  TypeId type,
                                                                  StringView name) noexcept {
    if (auto checked = Check(world); !checked) {
        return Result<ObjectHandle>::Failure(checked.Error());
    }

    return editor::NewSubobjectRecorded(history_, world, outer, type, name);
}

Result<void>
TerrainEditorUnrecordedSink::DestroySubobjects(World& world,
                                               Span<const ObjectHandle> objects) noexcept {
    if (auto checked = Check(world); !checked) {
        return checked;
    }

    return editor::DestroySubobjectsRecorded(history_, world, objects);
}

Result<void> TerrainEditorUnrecordedSink::SpawnActors(World& world,
                                                      Span<const TerrainActorSpawn> spawns,
                                                      Span<ObjectHandle> spawned) noexcept {
    if (auto checked = Check(world); !checked) {
        return checked;
    }

    return TerrainEditorStructuralEdits::SpawnActors(history_, world, spawns, spawned);
}

Result<void> TerrainEditorUnrecordedSink::DestroyActors(World& world,
                                                        Span<const ObjectHandle> actors) noexcept {
    if (auto checked = Check(world); !checked) {
        return checked;
    }

    return editor::DestroyActorsRecorded(history_, world, actors);
}

Result<void> TerrainEditorUnrecordedSink::AddComponents(World& world,
                                                        Span<const TerrainComponentAdd> adds,
                                                        Span<ObjectHandle> added) noexcept {
    if (auto checked = Check(world); !checked) {
        return checked;
    }

    return TerrainEditorStructuralEdits::AddComponents(history_, world, adds, added);
}

Result<void>
TerrainEditorUnrecordedSink::DestroyComponents(World& world,
                                               Span<const ObjectHandle> components) noexcept {
    if (auto checked = Check(world); !checked) {
        return checked;
    }

    return editor::DestroyComponentsRecorded(history_, world, components);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
