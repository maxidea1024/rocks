#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include <Core/Diagnostics/Log.h>
#include <Material/EngineMaterialIds.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneConnection{"WorldIntegration.RenderScene"};

} // namespace

RenderSceneConnection::RenderSceneConnection(Allocator& allocator, RenderSceneResources& resources,
                                             render::RenderLane& lane) noexcept
    : allocator_(allocator), resources_(resources), lane_(lane), worlds_(allocator),
      meshes_(allocator), materials_(allocator), meshSlots_(allocator), materialSlots_(allocator),
      releases_(allocator), removedScenes_(allocator) {
}

RenderSceneConnection::~RenderSceneConnection() noexcept {
    // 월드는 먼저 떼어져 있어야 한다(월드 서브시스템이 포인터를 잡는다).
    if (!worlds_.IsEmpty()) {
        Log::Error(LogRenderSceneConnection,
                   "Render scene connection destroyed with {Count} worlds still attached",
                   static_cast<uint64>(worlds_.Size()));
    }

    // 남은 자원을 놓는다(렌더 lane은 이미 멈췄다 — 호스트 종료 순서).
    if (started_) {
        UnuseMaterial(EngineDefaultSurfaceMaterialId);
    }

    for (const Retiring& entry : releases_) {
        ReleaseResource(entry);
    }

    releases_.Clear();
    meshes_.ForEach(
        [this](const AssetId& asset, Shared&) noexcept { resources_.ReleaseMesh(asset); });
    materials_.ForEach(
        [this](const AssetId& asset, Shared&) noexcept { resources_.ReleaseMaterial(asset); });
}

Result<void> RenderSceneConnection::Start() noexcept {
    if (started_) {
        return Result<void>::Success();
    }

    auto used = UseMaterial(EngineDefaultSurfaceMaterialId);
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    started_ = true;
    return Result<void>::Success();
}

Result<render::RenderSceneId>
RenderSceneConnection::AddWorld(RenderSceneSubsystem& world) noexcept {
    if (auto pushed = worlds_.TryPushBack(&world); !pushed) {
        return Result<render::RenderSceneId>::Failure(pushed.Error());
    }

    render::RenderSceneId scene;
    scene.index = nextSceneIndex_++;
    return Result<render::RenderSceneId>::Success(scene);
}

void RenderSceneConnection::RemoveWorld(RenderSceneSubsystem& world) noexcept {
    for (usize index = 0; index < worlds_.Size(); ++index) {
        if (worlds_[index] == &world) {
            if (!removedScenes_.TryPushBack(world.SceneId())) {
                Log::Error(LogRenderSceneConnection,
                           "Render scene {Scene} removal could not be queued; the renderer keeps "
                           "the scene until shutdown",
                           static_cast<uint64>(world.SceneId().index));
            }

            (void)worlds_.TryRemoveAt(index);
            return;
        }
    }
}

Result<SlotHandle> RenderSceneConnection::Allocate(SlotPool& pool) noexcept {
    uint32 index = 0;
    if (!pool.free.IsEmpty()) {
        index = pool.free[pool.free.Size() - 1];
        (void)pool.free.TryPopBack();
    } else {
        if (pool.generations.Size() >= render::RenderIdIndexLimit) {
            return Result<SlotHandle>::Failure(ErrorCode::CapacityExceeded);
        }

        if (auto pushed = pool.generations.TryPushBack(0); !pushed) {
            return Result<SlotHandle>::Failure(pushed.Error());
        }

        index = static_cast<uint32>(pool.generations.Size() - 1);
    }

    return Result<SlotHandle>::Success(SlotHandle{index, ++pool.generations[index]});
}

void RenderSceneConnection::Free(SlotPool& pool, SlotHandle slot) noexcept {
    (void)pool.free.TryPushBack(slot.index);
}

Result<void> RenderSceneConnection::Use(HashMap<AssetId, Shared, AssetIdHash>& table,
                                        SlotPool& pool, AssetId asset, bool mesh,
                                        SlotHandle& out) noexcept {
    if (Shared* existing = table.Find(asset)) {
        ++existing->users;
        out = existing->slot;
        return Result<void>::Success();
    }

    auto acquired = mesh ? resources_.AcquireMesh(asset) : resources_.AcquireMaterial(asset);
    if (!acquired) {
        return acquired;
    }

    auto slot = Allocate(pool);
    if (!slot) {
        mesh ? resources_.ReleaseMesh(asset) : resources_.ReleaseMaterial(asset);
        return Result<void>::Failure(slot.Error());
    }

    Shared shared;
    shared.slot = slot.Value();
    shared.users = 1;
    if (auto inserted = table.Insert(asset, shared); !inserted) {
        Free(pool, slot.Value());
        mesh ? resources_.ReleaseMesh(asset) : resources_.ReleaseMaterial(asset);
        return Result<void>::Failure(inserted.Error());
    }

    out = slot.Value();
    return Result<void>::Success();
}

void RenderSceneConnection::Unuse(HashMap<AssetId, Shared, AssetIdHash>& table, AssetId asset,
                                  bool mesh) noexcept {
    Shared* shared = table.Find(asset);
    if (shared == nullptr || --shared->users != 0) {
        return;
    }

    Retiring entry;
    entry.asset = asset;
    entry.slot = shared->slot;
    entry.mesh = mesh;
    entry.removeNeeded = shared->added;
    (void)table.Erase(asset);
    if (!entry.removeNeeded) {
        // 렌더러에 보낸 적이 없다 — 바로 놓는다.
        Free(mesh ? meshSlots_ : materialSlots_, entry.slot);
        ReleaseResource(entry);
        return;
    }

    if (!releases_.TryPushBack(entry)) {
        Log::Fatal(LogRenderSceneConnection, "Render scene could not queue a resource removal");
    }
}

Result<render::RenderMeshId> RenderSceneConnection::UseMesh(AssetId mesh) noexcept {
    SlotHandle slot;
    if (auto used = Use(meshes_, meshSlots_, mesh, true, slot); !used) {
        return Result<render::RenderMeshId>::Failure(used.Error());
    }

    return Result<render::RenderMeshId>::Success(render::RenderMeshId{slot});
}

void RenderSceneConnection::UnuseMesh(AssetId mesh) noexcept {
    Unuse(meshes_, mesh, true);
}

Result<render::RenderMaterialId> RenderSceneConnection::UseMaterial(AssetId material) noexcept {
    if (material.IsNull()) {
        return Result<render::RenderMaterialId>::Success(render::RenderMaterialId{});
    }

    SlotHandle slot;
    if (auto used = Use(materials_, materialSlots_, material, false, slot); !used) {
        return Result<render::RenderMaterialId>::Failure(used.Error());
    }

    return Result<render::RenderMaterialId>::Success(render::RenderMaterialId{slot});
}

void RenderSceneConnection::UnuseMaterial(AssetId material) noexcept {
    if (!material.IsNull()) {
        Unuse(materials_, material, false);
    }
}

bool RenderSceneConnection::FindMesh(AssetId mesh, StaticMeshRenderInfo& out) const noexcept {
    return resources_.FindMesh(mesh, out);
}

bool RenderSceneConnection::FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept {
    return resources_.FindMaterial(material, out);
}

void RenderSceneConnection::ReleaseResource(const Retiring& entry) noexcept {
    if (entry.mesh) {
        resources_.ReleaseMesh(entry.asset);
    } else {
        resources_.ReleaseMaterial(entry.asset);
    }
}

void RenderSceneConnection::Update() noexcept {
    usize kept = 0;
    for (usize index = 0; index < releases_.Size(); ++index) {
        const Retiring& entry = releases_[index];
        if (entry.markerSet && lane_.IsReached(entry.marker)) {
            ReleaseResource(entry);
            continue;
        }

        releases_[kept++] = releases_[index];
    }

    (void)releases_.TryResize(kept);
    if (!started_) {
        return;
    }

    MaterialRenderInfo info;
    if (resources_.FindMaterial(EngineDefaultSurfaceMaterialId, info) &&
        info.state == MaterialRenderState::Failed && !defaultFatalReported_) {
        defaultFatalReported_ = true;
        Log::Fatal(LogRenderSceneConnection,
                   "The engine default material {Asset} could not be prepared ({Error}); it is a "
                   "required cooked asset",
                   EngineDefaultSurfaceMaterialId, ErrorCodeName(info.error));
    }
}

bool RenderSceneConnection::IsReady() const noexcept {
    MaterialRenderInfo info;
    return started_ && resources_.FindMaterial(EngineDefaultSurfaceMaterialId, info) &&
           info.state == MaterialRenderState::Ready;
}

Result<void> RenderSceneConnection::BuildFrame(FrameArena& arena, RenderSceneViewSource views,
                                               void* user, RenderSceneFrame& out) noexcept {
    out = RenderSceneFrame{};
    if (!IsReady()) {
        return Result<void>::Success();
    }

    auto scenes = arena.TryNewArray<render::RenderSceneId>(removedScenes_.Size());
    if (!scenes) {
        return Result<void>::Failure(scenes.Error());
    }

    for (usize index = 0; index < removedScenes_.Size(); ++index) {
        scenes.Value()[index] = removedScenes_[index];
    }

    removedScenesInFlight_ = removedScenes_.Size();
    out.removedScenes =
        Span<const render::RenderSceneId>(scenes.Value().Data(), removedScenes_.Size());
    if (worlds_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 전역 추가(준비된 것만 — 인스턴스는 준비된 메시·머티리얼만 쓴다)와 제거다.
    usize meshAdds = 0;
    usize materialAdds = 0;
    meshes_.ForEach([&](const AssetId& asset, Shared& shared) noexcept {
        StaticMeshRenderInfo info;
        shared.addInFlight =
            !shared.added && resources_.FindMesh(asset, info) && info.desc != nullptr;
        meshAdds += shared.addInFlight ? 1u : 0u;
    });
    materials_.ForEach([&](const AssetId& asset, Shared& shared) noexcept {
        MaterialRenderInfo info;
        shared.addInFlight =
            !shared.added && resources_.FindMaterial(asset, info) && info.desc != nullptr;
        materialAdds += shared.addInFlight ? 1u : 0u;
    });
    usize meshRemoves = 0;
    usize materialRemoves = 0;
    for (Retiring& entry : releases_) {
        entry.removeInFlight = entry.removeNeeded && !entry.markerSet;
        meshRemoves += entry.removeInFlight && entry.mesh ? 1u : 0u;
        materialRemoves += entry.removeInFlight && !entry.mesh ? 1u : 0u;
    }

    auto packets = arena.TryNewArray<render::RendererFramePacket>(worlds_.Size());
    auto meshAddArray = arena.TryNewArray<render::RenderMeshAdd>(meshAdds);
    auto materialAddArray = arena.TryNewArray<render::RenderMaterialAdd>(materialAdds);
    auto meshRemoveArray = arena.TryNewArray<render::RenderMeshId>(meshRemoves);
    auto materialRemoveArray = arena.TryNewArray<render::RenderMaterialId>(materialRemoves);
    if (!packets || !meshAddArray || !materialAddArray || !meshRemoveArray ||
        !materialRemoveArray) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize mesh = 0;
    meshes_.ForEach([&](const AssetId& asset, Shared& shared) noexcept {
        StaticMeshRenderInfo info;
        if (shared.addInFlight && resources_.FindMesh(asset, info)) {
            meshAddArray.Value()[mesh++] =
                render::RenderMeshAdd{render::RenderMeshId{shared.slot}, *info.desc};
        }
    });
    usize material = 0;
    materials_.ForEach([&](const AssetId& asset, Shared& shared) noexcept {
        MaterialRenderInfo info;
        if (shared.addInFlight && resources_.FindMaterial(asset, info)) {
            materialAddArray.Value()[material++] =
                render::RenderMaterialAdd{render::RenderMaterialId{shared.slot}, *info.desc};
        }
    });
    usize meshRemove = 0;
    usize materialRemove = 0;
    for (const Retiring& entry : releases_) {
        if (!entry.removeInFlight) {
            continue;
        }

        if (entry.mesh) {
            meshRemoveArray.Value()[meshRemove++] = render::RenderMeshId{entry.slot};
        } else {
            materialRemoveArray.Value()[materialRemove++] = render::RenderMaterialId{entry.slot};
        }
    }

    const Shared* engineDefault = materials_.Find(EngineDefaultSurfaceMaterialId);
    for (usize index = 0; index < worlds_.Size(); ++index) {
        RenderSceneSubsystem& world = *worlds_[index];
        render::RendererFramePacket& packet = packets.Value()[index];
        if (auto prepared = world.Prepare(); !prepared) {
            return prepared;
        }

        if (auto built = world.BuildChanges(arena, packet.changes); !built) {
            return built;
        }

        packet.scene = world.SceneId();
        if (index == 0) {
            packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(
                materialAddArray.Value().Data(), materialAdds);
            packet.changes.meshAdds =
                Span<const render::RenderMeshAdd>(meshAddArray.Value().Data(), meshAdds);
        }

        if (index + 1 == worlds_.Size()) {
            packet.changes.meshRemoves =
                Span<const render::RenderMeshId>(meshRemoveArray.Value().Data(), meshRemoves);
            packet.changes.materialRemoves = Span<const render::RenderMaterialId>(
                materialRemoveArray.Value().Data(), materialRemoves);
        }

        // 각 월드의 첫 packet에 엔진 기본 머티리얼을 싣는다(렌더러 전역 — 같은 id 반복은 무동작).
        if (!world.EngineDefaultSent() && engineDefault != nullptr) {
            packet.changes.engineDefaultMaterial = render::RenderMaterialId{engineDefault->slot};
            world.SetEngineDefaultInFlight(true);
        }

        render::ViewDesc view;
        World* host = world.GetWorldOrNull();
        if (views != nullptr && host != nullptr && views(user, *host, view)) {
            auto copied = arena.TryNewArray<render::ViewDesc>(1);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            copied.Value()[0] = view;
            packet.views = Span<const render::ViewDesc>(copied.Value().Data(), 1);
        }
    }

    out.packets = Span<const render::RendererFramePacket>(packets.Value().Data(), worlds_.Size());
    return Result<void>::Success();
}

void RenderSceneConnection::Commit(bool accepted) noexcept {
    for (RenderSceneSubsystem* world : worlds_) {
        world->Commit(accepted);
    }

    meshes_.ForEach([accepted](const AssetId&, Shared& shared) noexcept {
        shared.added = shared.added || (accepted && shared.addInFlight);
        shared.addInFlight = false;
    });
    materials_.ForEach([accepted](const AssetId&, Shared& shared) noexcept {
        shared.added = shared.added || (accepted && shared.addInFlight);
        shared.addInFlight = false;
    });
    if (!accepted) {
        for (Retiring& entry : releases_) {
            entry.removeInFlight = false;
        }

        removedScenesInFlight_ = 0;
        return;
    }

    // 제거가 받아들여졌다 — id index를 다시 쓰고, 자원은 lane 표지가 도달한 뒤 놓는다.
    bool anyRemoved = false;
    for (Retiring& entry : releases_) {
        if (entry.removeInFlight) {
            Free(entry.mesh ? meshSlots_ : materialSlots_, entry.slot);
            anyRemoved = true;
        }
    }

    if (anyRemoved) {
        auto marker = lane_.PostMarker();
        for (Retiring& entry : releases_) {
            if (!entry.removeInFlight) {
                continue;
            }

            entry.removeInFlight = false;
            entry.removeNeeded = false;
            if (marker) {
                entry.marker = marker.Value();
                entry.markerSet = true;
            } else {
                // lane이 멈췄다(종료) — 그 뒤로 렌더 작업이 없으므로 바로 놓는다.
                ReleaseResource(entry);
                entry.asset = AssetId{};
            }
        }

        usize kept = 0;
        for (usize index = 0; index < releases_.Size(); ++index) {
            if (!releases_[index].asset.IsNull()) {
                releases_[kept++] = releases_[index];
            }
        }

        (void)releases_.TryResize(kept);
    }

    // 실은 사라진 장면을 앞에서 지운다.
    Array<render::RenderSceneId> kept(allocator_);
    for (usize index = removedScenesInFlight_; index < removedScenes_.Size(); ++index) {
        (void)kept.TryPushBack(removedScenes_[index]);
    }

    removedScenes_ = Move(kept);
    removedScenesInFlight_ = 0;
}

} // namespace rocks
