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
      meshes_(allocator), materials_(allocator), textures_(allocator), meshSlots_(allocator),
      materialSlots_(allocator), releases_(allocator), removedScenes_(allocator) {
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
    textures_.ForEach(
        [this](const AssetId& asset, Shared&) noexcept { resources_.ReleaseTexture(asset); });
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
                                        SlotPool& pool, AssetId asset, bool mesh, SlotHandle& out,
                                        AssetId skinnedSource) noexcept {
    if (Shared* existing = table.Find(asset)) {
        ++existing->users;
        out = existing->slot;
        return Result<void>::Success();
    }

    auto acquired = !skinnedSource.IsNull() ? resources_.AcquireSkinnedMesh(asset, skinnedSource)
                    : mesh                  ? resources_.AcquireMesh(asset)
                                            : resources_.AcquireMaterial(asset);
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
    // BuildFrame과 Commit 사이에는 게임 코드가 돌지 않는다(실은 추가의 받아들여짐을 모른다 — 계약).
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneConnection,
                   "A render resource was released between BuildFrame and Commit");
    }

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

Result<render::RenderMeshId> RenderSceneConnection::UseMesh(AssetId mesh,
                                                            AssetId skinnedSource) noexcept {
    SlotHandle slot;
    if (auto used = Use(meshes_, meshSlots_, mesh, true, slot, skinnedSource); !used) {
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

Result<void> RenderSceneConnection::UseTexture(AssetId texture) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Shared* existing = textures_.Find(texture)) {
        ++existing->users;
        return Result<void>::Success();
    }

    if (auto acquired = resources_.AcquireTexture(texture); !acquired) {
        return acquired;
    }

    Shared shared;
    shared.users = 1;
    if (auto inserted = textures_.Insert(texture, shared); !inserted) {
        resources_.ReleaseTexture(texture);
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

void RenderSceneConnection::UnuseTexture(AssetId texture) noexcept {
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneConnection,
                   "A render texture was released between BuildFrame and Commit");
    }

    Shared* shared = textures_.Find(texture);
    if (shared == nullptr || --shared->users != 0) {
        return;
    }

    (void)textures_.Erase(texture);
    // 렌더러가 아직 handle을 쓸 수 있다 — 다음 받아들여진 packet 뒤 표지가 도달하면 놓는다.
    Retiring entry;
    entry.asset = texture;
    entry.texture = true;
    if (!releases_.TryPushBack(entry)) {
        Log::Fatal(LogRenderSceneConnection, "Render scene could not queue a texture release");
    }
}

bool RenderSceneConnection::FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept {
    return resources_.FindTexture(texture, out);
}

bool RenderSceneConnection::FindMesh(AssetId mesh, StaticMeshRenderInfo& out) const noexcept {
    return resources_.FindMesh(mesh, out);
}

bool RenderSceneConnection::FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept {
    return resources_.FindMaterial(material, out);
}

void RenderSceneConnection::ReleaseResource(const Retiring& entry) noexcept {
    if (entry.texture) {
        resources_.ReleaseTexture(entry.asset);
    } else if (entry.mesh) {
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
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneConnection, "RenderSceneConnection::BuildFrame called twice "
                                             "without Commit");
    }

    if (!IsReady()) {
        // 기본 머티리얼을 오래 기다리면 한 번 알린다(Failed는 Update가 Fatal).
        if (started_ && ++notReadyFrames_ > RenderSceneLongWaitFrames && !notReadyReported_) {
            notReadyReported_ = true;
            Log::Info(LogRenderSceneConnection,
                      "Render scenes wait {Frames} frames for the engine default material {Asset}",
                      static_cast<uint64>(notReadyFrames_), EngineDefaultSurfaceMaterialId);
        }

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
    // 모든 월드의 대기 프리미티브를 먼저 본다 — 같은 프레임에 준비된 인스턴스의 메시·머티리얼이
    // 이번 전역 추가에 들어가야 한다(리뷰 반영).
    for (RenderSceneSubsystem* world : worlds_) {
        if (auto prepared = world->Prepare(); !prepared) {
            return prepared;
        }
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

    // 월드가 없어도 전역 제거가 있으면 관리용 장면(index 0 — 월드 장면은 1부터) packet 하나에
    // 싣는다 (Retiring 자원이 월드가 생길 때까지 남지 않게).
    const bool housekeeping = worlds_.IsEmpty() && (meshRemoves + materialRemoves) != 0;
    if (worlds_.IsEmpty() && !housekeeping) {
        buildOpen_ = true;
        return Result<void>::Success();
    }

    const usize packetCount = housekeeping ? 1 : worlds_.Size();
    auto packets = arena.TryNewArray<render::RendererFramePacket>(packetCount);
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

    if (housekeeping) {
        render::RendererFramePacket& packet = packets.Value()[0];
        packet.scene = render::RenderSceneId{};
        packet.changes.meshRemoves =
            Span<const render::RenderMeshId>(meshRemoveArray.Value().Data(), meshRemoves);
        packet.changes.materialRemoves = Span<const render::RenderMaterialId>(
            materialRemoveArray.Value().Data(), materialRemoves);
        out.packets = Span<const render::RendererFramePacket>(packets.Value().Data(), 1);
        buildOpen_ = true;
        return Result<void>::Success();
    }

    const Shared* engineDefault = materials_.Find(EngineDefaultSurfaceMaterialId);
    for (usize index = 0; index < worlds_.Size(); ++index) {
        RenderSceneSubsystem& world = *worlds_[index];
        render::RendererFramePacket& packet = packets.Value()[index];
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
    buildOpen_ = true;
    return Result<void>::Success();
}

bool RenderSceneConnection::IsMeshSendable(AssetId mesh) const noexcept {
    const Shared* shared = meshes_.Find(mesh);
    return shared != nullptr && (shared->added || shared->addInFlight);
}

bool RenderSceneConnection::IsMaterialSendable(AssetId material) const noexcept {
    if (material.IsNull()) {
        return true;
    }

    const Shared* shared = materials_.Find(material);
    return shared != nullptr && (shared->added || shared->addInFlight);
}

void RenderSceneConnection::Commit(bool accepted) noexcept {
    buildOpen_ = false;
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

    // 제거가 받아들여졌다 — id index를 다시 쓰고, 자원은 lane 표지가 도달한 뒤 놓는다. 표지가 없는
    // 텍스처도 이 packet 뒤 표지를 단다(그 handle을 실은 desc는 이 packet까지 바뀌었다). 빈
    // BuildFrame(기본 머티리얼 Ready 전) 뒤의 Commit(true)도 여기 오지만, 그때는 아직 장면 packet을
    // 보낸 적이 없어 렌더러가 쥔 텍스처 handle이 없다(Ready는 되돌아가지 않는다 — Failed는 Fatal).
    bool anyRemoved = false;
    for (Retiring& entry : releases_) {
        if (entry.removeInFlight) {
            Free(entry.mesh ? meshSlots_ : materialSlots_, entry.slot);
            anyRemoved = true;
        }

        if (entry.texture && !entry.markerSet) {
            entry.removeInFlight = true;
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
