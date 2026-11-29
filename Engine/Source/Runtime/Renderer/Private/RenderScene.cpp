#include <Renderer/RenderScene.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

// 아래 둘은 용량을 먼저 확보한 배열만 부른다(실패하지 않는다 — Reserve).
template <typename T>
void ResizeReserved(Array<T>& values, usize size) noexcept {
    (void)values.TryResize(size);
}

void PushReserved(Array<uint32>& values, uint32 value) noexcept {
    (void)values.TryPushBack(value);
}

} // namespace

RenderScene::RenderScene(Allocator& allocator, RenderSceneId id) noexcept
    : id_(id), generation_(allocator), alive_(allocator), mesh_(allocator),
      localToWorld_(allocator), previousLocalToWorld_(allocator), actorWorldPosition_(allocator),
      flags_(allocator), maxDrawDistance_(allocator), worldBounds_(allocator),
      negativeDeterminant_(allocator), dirtyFrame_(allocator), transformFrame_(allocator),
      teleportFrame_(allocator), drawItems_(allocator), dirtyRows_(allocator),
      removedRows_(allocator), movedThisFrame_(allocator), movedLastFrame_(allocator) {
}

Result<void> RenderScene::Reserve(const SceneChangeList& changes) noexcept {
    usize rows = alive_.Size();
    for (const RenderInstanceAdd& add : changes.adds) {
        // 상한을 넘는 index는 적용 때 계약 위반이다(행을 늘리지 않는다).
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= rows) {
            rows = static_cast<usize>(add.id.slot.index) + 1;
        }
    }

    // 실패하면 아무것도 바꾸지 않도록 모든 용량을 먼저 확보한다.
    Result<void> reserved = Result<void>::Success();
    const auto ensure = [&reserved](auto& values, usize capacity) noexcept {
        if (reserved) {
            reserved = values.TryEnsureCapacity(capacity);
        }
    };
    ensure(generation_, rows);
    ensure(alive_, rows);
    ensure(mesh_, rows);
    ensure(localToWorld_, rows);
    ensure(previousLocalToWorld_, rows);
    ensure(actorWorldPosition_, rows);
    ensure(flags_, rows);
    ensure(maxDrawDistance_, rows);
    ensure(worldBounds_, rows);
    ensure(negativeDeterminant_, rows);
    ensure(dirtyFrame_, rows);
    ensure(transformFrame_, rows);
    ensure(teleportFrame_, rows);
    ensure(drawItems_, rows * MeshPassCount);
    ensure(dirtyRows_, rows);
    ensure(removedRows_, rows);
    ensure(movedThisFrame_, rows);
    ensure(movedLastFrame_, rows);
    if (!reserved) {
        return reserved;
    }

    ResizeReserved(generation_, rows);
    ResizeReserved(alive_, rows);
    ResizeReserved(mesh_, rows);
    ResizeReserved(localToWorld_, rows);
    ResizeReserved(previousLocalToWorld_, rows);
    ResizeReserved(actorWorldPosition_, rows);
    ResizeReserved(flags_, rows);
    ResizeReserved(maxDrawDistance_, rows);
    ResizeReserved(worldBounds_, rows);
    ResizeReserved(negativeDeterminant_, rows);
    ResizeReserved(dirtyFrame_, rows);
    ResizeReserved(transformFrame_, rows);
    ResizeReserved(teleportFrame_, rows);
    ResizeReserved(drawItems_, rows * MeshPassCount);
    return Result<void>::Success();
}

Result<void> RenderScene::ApplyInstanceChanges(const SceneChangeList& changes,
                                               RenderMeshTable& meshes, uint64 frame) noexcept {
    if (frame <= lastFrame_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = Reserve(changes); !reserved) {
        return reserved;
    }

    lastFrame_ = frame;

    dirtyRows_.Clear();
    removedRows_.Clear();

    for (const RenderInstanceId id : changes.removes) {
        if (CheckLive(id, "remove")) {
            RemoveRow(id.slot.index, meshes);
        }
    }

    for (const RenderInstanceAdd& add : changes.adds) {
        const RenderInstanceDesc& desc = add.desc;
        if (add.id.IsNull()) {
            Violation("add", add.id, "null instance id");
            continue;
        }

        const uint32 row = add.id.slot.index;
        if (row >= RenderIdIndexLimit) {
            Violation("add", add.id, "instance index exceeds RenderIdIndexLimit");
            continue;
        }

        if (alive_[row]) {
            Violation("add", add.id, "instance index is already live");
            continue;
        }

        if (add.id.slot.generation <= generation_[row]) {
            Violation("add", add.id, "generation is not newer than the removed instance");
            continue;
        }

        if (desc.kind != RenderInstanceKind::StaticMesh) {
            Violation("add", add.id, "unknown instance kind");
            continue;
        }

        if (!meshes.Contains(desc.mesh)) {
            Violation("add", add.id, "mesh id is not live");
            continue;
        }

        if (!desc.localToWorld.IsFinite() || !desc.actorWorldPosition.IsFinite() ||
            !math::IsFinite(desc.maxDrawDistance) || desc.maxDrawDistance < 0.0) {
            Violation("add", add.id, "transform or draw distance is not finite");
            continue;
        }

        generation_[row] = add.id.slot.generation;
        alive_[row] = true;
        mesh_[row] = desc.mesh;
        localToWorld_[row] = desc.localToWorld;
        previousLocalToWorld_[row] = desc.localToWorld;
        actorWorldPosition_[row] = desc.actorWorldPosition;
        flags_[row] = desc.flags;
        maxDrawDistance_[row] = desc.maxDrawDistance;
        transformFrame_[row] = 0;
        teleportFrame_[row] = 0;
        meshes.AddUser(desc.mesh);
        ++liveCount_;
        UpdateWorldState(row, meshes);
        RebuildDrawItems(row);
        MarkDirty(row, frame);
    }

    for (const RenderInstanceTransform& update : changes.transforms) {
        if (!CheckLive(update.id, "transform")) {
            continue;
        }

        if (!update.localToWorld.IsFinite() || !update.actorWorldPosition.IsFinite()) {
            Violation("transform", update.id, "transform is not finite");
            continue;
        }

        const uint32 row = update.id.slot.index;
        if (transformFrame_[row] != frame) {
            // 이 프레임 첫 갱신이다: 이전 = 프레임 시작의 현재.
            transformFrame_[row] = frame;
            previousLocalToWorld_[row] = localToWorld_[row];
            PushReserved(movedThisFrame_, row);
        }

        if (update.teleport) {
            teleportFrame_[row] = frame;
        }

        localToWorld_[row] = update.localToWorld;
        actorWorldPosition_[row] = update.actorWorldPosition;
        // teleport는 그 프레임 동안 유지한다(뒤 갱신도 이전 = 현재 — velocity 0).
        if (teleportFrame_[row] == frame) {
            previousLocalToWorld_[row] = update.localToWorld;
        }

        const bool wasNegative = negativeDeterminant_[row];
        UpdateWorldState(row, meshes);
        if (negativeDeterminant_[row] != wasNegative) {
            RebuildDrawItems(row);
        }

        MarkDirty(row, frame);
    }

    for (const RenderInstanceFlagsUpdate& update : changes.flagUpdates) {
        if (!CheckLive(update.id, "flags")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        flags_[row] = update.flags;
        MarkDirty(row, frame);
    }

    // 직전 프레임에 움직였고 이번에 갱신이 없는 행은 이전 = 현재로 바꾸고 다시 올린다(22.3절).
    for (const uint32 row : movedLastFrame_) {
        if (alive_[row] && transformFrame_[row] != frame &&
            !(previousLocalToWorld_[row] == localToWorld_[row])) {
            previousLocalToWorld_[row] = localToWorld_[row];
            MarkDirty(row, frame);
        }
    }

    movedLastFrame_.Clear();
    (void)movedLastFrame_.TryAppend(movedThisFrame_.View());
    movedThisFrame_.Clear();
    dirtyRows_.Sort();
    removedRows_.Sort();
    ++applyCount_;
    return Result<void>::Success();
}

void RenderScene::Clear(RenderMeshTable& meshes) noexcept {
    // 제거 행 목록은 행 수만큼 용량이 있다(Reserve) — 행마다 한 번이다.
    removedRows_.Clear();
    for (uint32 row = 0; row < alive_.Size(); ++row) {
        if (alive_[row]) {
            RemoveRow(row, meshes);
        }
    }

    dirtyRows_.Clear();
    movedThisFrame_.Clear();
    movedLastFrame_.Clear();
}

bool RenderScene::IsAlive(RenderInstanceId id) const noexcept {
    return !id.IsNull() && id.slot.index < alive_.Size() && alive_[id.slot.index] &&
           generation_[id.slot.index] == id.slot.generation;
}

bool RenderScene::CheckLive(RenderInstanceId id, const char* command) noexcept {
    if (IsAlive(id)) {
        return true;
    }

    Violation(command, id, "instance id is not live (stale generation or never added)");
    return false;
}

void RenderScene::Violation(const char* command, RenderInstanceId id, const char* reason) noexcept {
    ++contractViolations_;
    Log::Error(LogRenderer,
               "Render scene {Command} ignored for instance {Index}:{Generation}: {Reason}",
               command, id.slot.index, id.slot.generation, reason);
}

void RenderScene::MarkDirty(uint32 row, uint64 frame) noexcept {
    if (dirtyFrame_[row] != frame) {
        dirtyFrame_[row] = frame;
        PushReserved(dirtyRows_, row);
    }
}

void RenderScene::UpdateWorldState(uint32 row, const RenderMeshTable& meshes) noexcept {
    const RenderMesh* mesh = meshes.Find(mesh_[row]);
    const BoxSphereBounds<double> local{mesh->bounds.center, mesh->bounds.extent,
                                        mesh->bounds.sphereRadius};
    worldBounds_[row] = TransformBoxSphereBounds(local, localToWorld_[row]);
    negativeDeterminant_[row] = localToWorld_[row].Determinant() < 0.0;
}

void RenderScene::RebuildDrawItems(uint32 row) noexcept {
    const graphics::CullMode cull =
        negativeDeterminant_[row] ? graphics::CullMode::Front : graphics::CullMode::Back;
    for (uint32 pass = 0; pass < MeshPassCount; ++pass) {
        drawItems_[row * MeshPassCount + pass] =
            DrawItemKey{static_cast<MeshPass>(pass), mesh_[row], cull};
    }

    ++drawItemRebuilds_;
}

void RenderScene::RemoveRow(uint32 row, RenderMeshTable& meshes) noexcept {
    alive_[row] = false;
    meshes.RemoveUser(mesh_[row]);
    --liveCount_;
    PushReserved(removedRows_, row);
}

} // namespace rocks::render
