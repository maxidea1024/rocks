#include <WorldIntegration/Rendering/RenderSceneConnection.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Config/ConfigSnapshot.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/EngineMaterialIds.h>
#include <Platform/Memory.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <RenderData/SceneBufferLimits.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "../RenderLodSettings.h"
#include "MaterialCollectionLayouts.h"
#include "RenderVolumeLightmapHold.h"
#include "SceneFrameTime.h"
#include "SceneMeshRecord.h"

namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneConnection{"WorldIntegration.RenderScene"};

// 계수 텍스처의 세로에는 색과 방향이 반씩 있다(X × 2Y).
constexpr uint32 LightmapCoefficientHalves = 2;

// view의 후처리 머티리얼 목록과 값을 arena에 복사하고 그쪽을 가리키게 한다(Docs/Design/Renderer
// 51.9.7절 — view를 채운 쪽의 저장소는 packet보다 먼저 사라질 수 있다). 오류: arena 할당 실패.
Result<void> CopyPostMaterials(FrameArena& arena, render::ViewDesc& view) noexcept {
    const Span<const render::ViewPostMaterial> source = view.postMaterials;
    if (source.IsEmpty()) {
        return Result<void>::Success();
    }

    usize valueCount = 0;
    for (const render::ViewPostMaterial& entry : source) {
        valueCount += entry.parameterValues.Size();
    }

    auto entries = arena.TryNewArray<render::ViewPostMaterial>(source.Size());
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    auto values = arena.TryNewArray<Vec4d>(valueCount);
    if (!values) {
        return Result<void>::Failure(values.Error());
    }

    usize next = 0;
    for (usize index = 0; index < source.Size(); ++index) {
        const render::ViewPostMaterial& from = source[index];
        render::ViewPostMaterial& to = entries.Value()[index];
        to.material = from.material;
        const usize first = next;
        for (const Vec4d& value : from.parameterValues) {
            values.Value()[next++] = value;
        }

        to.parameterValues = Span<const Vec4d>(values.Value().Data() + first, next - first);
    }

    view.postMaterials =
        Span<const render::ViewPostMaterial>(entries.Value().Data(), entries.Value().Size());
    return Result<void>::Success();
}

// ids를 arena에 복사해 out이 가리키게 한다.
template <class Id>
Result<void> CopyIds(FrameArena& arena, const Array<Id>& ids, Span<const Id>& out) noexcept {
    auto copied = arena.TryNewArray<Id>(ids.Size());
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    for (usize index = 0; index < ids.Size(); ++index) {
        copied.Value()[index] = ids[index];
    }

    out = Span<const Id>(copied.Value().Data(), ids.Size());
    return Result<void>::Success();
}

} // namespace

RenderSceneConnection::RenderSceneConnection(Allocator& allocator, RenderSceneResources& resources,
                                             render::RenderLane& lane) noexcept
    : allocator_(allocator), resources_(resources), lane_(lane), worlds_(allocator),
      meshes_(allocator), runtimeMaterials_(allocator, resources), materials_(allocator),
      sceneMeshes_(allocator), textures_(allocator), fullTextureHolds_(allocator),
      subsurfaceProfiles_(allocator), toonProfiles_(allocator), specularProfiles_(allocator),
      sparseVolumeTextures_(allocator), lightmapAtlases_(allocator), materialProfiles_(allocator),
      materialSparseVolumes_(allocator), sentMaterialIds_(allocator), meshSlots_(allocator),
      materialSlots_(allocator), subsurfaceProfileSlots_(allocator), toonProfileSlots_(allocator),
      specularProfileSlots_(allocator), sparseVolumeTextureSlots_(allocator),
      lightmapAtlasSlots_(allocator), laneAtlases_(allocator), volumeLightmapSlots_(allocator),
      releases_(allocator), volumeReleases_(allocator), textureViewpoints_(allocator),
      removedScenes_(allocator), worldReports_(allocator), swap_(allocator) {
}

RenderSceneConnection::~RenderSceneConnection() noexcept {
    // 월드는 먼저 떼어져 있어야 한다(월드 서브시스템이 포인터를 잡는다).
    if (!worlds_.IsEmpty()) {
        Log::Error(LogRenderSceneConnection,
                   "Render scene connection destroyed with {Count} worlds still attached",
                   static_cast<uint64>(worlds_.Size()));
    }

    ReleaseAll();
}

Span<const streaming::StreamingViewpoint> RenderSceneConnection::TextureViewpoints() noexcept {
    usize most = 0;
    for (const RenderSceneSubsystem* world : worlds_) {
        most += world->TextureViewpoints().Size();
    }

    if (auto reserved = textureViewpoints_.TryReserve(most); !reserved) {
        if (!textureViewpointFailureReported_) {
            textureViewpointFailureReported_ = true;
            Log::Error(LogRenderSceneConnection,
                       "Texture streaming viewpoints could not be updated ({Error}); the previous "
                       "ones stay",
                       ErrorCodeName(reserved.Error()));
        }

        return textureViewpoints_.View();
    }

    textureViewpointFailureReported_ = false;
    textureViewpoints_.Clear();
    for (const RenderSceneSubsystem* world : worlds_) {
        for (const Optional<streaming::StreamingViewpoint>& viewpoint :
             world->TextureViewpoints()) {
            if (viewpoint.HasValue()) {
                streaming::StreamingViewpoint stored = viewpoint.Value();
                stored.world = world->TextureWorld();
                // 용량을 앞에서 잡았다.
                (void)textureViewpoints_.TryPushBack(stored);
            }
        }
    }

    return textureViewpoints_.View();
}

void RenderSceneConnection::Shutdown() noexcept {
    if (!worlds_.IsEmpty()) {
        Log::Error(LogRenderSceneConnection,
                   "Render scene connection cannot shut down while {Count} worlds are still "
                   "attached",
                   static_cast<uint64>(worlds_.Size()));
        return;
    }

    ReleaseAll();
}

void RenderSceneConnection::ReleaseAll() noexcept {
    if (released_) {
        return;
    }

    released_ = true;
    // 더 보낼 packet이 없으므로 렌더러의 제거를 기다리지 않는다(렌더 lane은 낸 프레임을 끝냈거나
    // Stop의 제거가 끝났다 — 호스트 종료 순서).
    if (started_ && !stopping_) {
        UnuseMaterial(EngineDefaultSurfaceMaterialId, MaterialUserKind::Measured);
    }

    // 마지막 월드를 뗀 뒤 BuildFrame이 없었으면 사용자 없는 기록이 남아 있다.
    RetireUnusedSceneMeshes();
    for (const Retiring& entry : releases_) {
        ReleaseResource(entry);
    }

    releases_.Clear();
    FreeVolumeReleases(true);
    ReleaseSceneMeshes();
    meshes_.ForEach(
        [this](const RenderMeshKey& mesh, Shared&) noexcept { resources_.ReleaseMesh(mesh); });
    materials_.ForEach([this](const SceneMaterialRef& material, Shared& shared) noexcept {
        if (shared.unmeasuredUsers != 0) {
            ReleaseMaterialResource(material, MaterialUserKind::Unmeasured);
        }

        ReleaseShared(material);
    });
    textures_.ForEach([this](const AssetId& asset, Shared&) noexcept {
        resources_.ReleaseTexture(asset, TextureUserKind::Full);
    });
    sparseVolumeTextures_.ForEach([this](const AssetId& asset, Shared&) noexcept {
        resources_.ReleaseSparseVolumeTexture(asset);
    });
    lightmapAtlases_.ForEach(
        [this](const RenderLightmapAtlasKey& atlas, Shared&) noexcept { ReleaseShared(atlas); });
    for (const LaneLightmapAtlas& atlas : laneAtlases_) {
        RetireLaneAtlasTextures(atlas.desc);
    }

    meshes_.Clear();
    materials_.Clear();
    textures_.Clear();
    fullTextureHolds_.Clear();
    sparseVolumeTextures_.Clear();
    lightmapAtlases_.Clear();
    laneAtlases_.Clear();
    stopping_ = true;
}

Result<void> RenderSceneConnection::Start() noexcept {
    if (started_) {
        return Result<void>::Success();
    }

    // 이 머티리얼로 대신 그리는 프리미티브가 텍스처의 크기를 알린다.
    auto used = UseMaterial(EngineDefaultSurfaceMaterialId, MaterialUserKind::Measured);
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    started_ = true;
    return Result<void>::Success();
}

void RenderSceneConnection::Stop() noexcept {
    if (!started_ || stopping_) {
        return;
    }

    if (!worlds_.IsEmpty()) {
        Log::Error(LogRenderSceneConnection,
                   "Render scene connection cannot stop while {Count} worlds are still attached",
                   static_cast<uint64>(worlds_.Size()));
        return;
    }

    stopping_ = true;
    ReleaseFullTextures(true);
    UnuseMaterial(EngineDefaultSurfaceMaterialId, MaterialUserKind::Measured);
}

Result<render::RenderSceneId>
RenderSceneConnection::AddWorld(RenderSceneSubsystem& world) noexcept {
    if (released_) {
        return Result<render::RenderSceneId>::Failure(ErrorCode::ShuttingDown);
    }

    if (auto attached = AttachReports(world); !attached) {
        return Result<render::RenderSceneId>::Failure(attached.Error());
    }

    if (auto pushed = worlds_.TryPushBack(&world); !pushed) {
        DetachReports(world);
        return Result<render::RenderSceneId>::Failure(pushed.Error());
    }

    World* host = world.GetWorldOrNull();
    if (auto attached = runtimeMaterials_.AttachStore(
            world.RuntimeMaterials(), host != nullptr ? host->Objects().Names() : nullptr);
        !attached) {
        (void)worlds_.TryPopBack();
        DetachReports(world);
        return Result<render::RenderSceneId>::Failure(attached.Error());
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

            runtimeMaterials_.DetachStore(world.RuntimeMaterials());
            DetachReports(world);
            (void)worlds_.TryRemoveAt(index);
            return;
        }
    }
}

Result<void> RenderSceneConnection::AttachReports(const RenderSceneSubsystem& world) noexcept {
    for (WorldReportSlot& slot : worldReports_) {
        if (slot.world == nullptr) {
            slot.world = &world;
            return Result<void>::Success();
        }
    }

    auto made = UniquePtr<WorldReports>::TryMake(allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    WorldReportSlot slot;
    slot.world = &world;
    slot.reports = Move(made.Value());
    return worldReports_.TryPushBack(Move(slot));
}

void RenderSceneConnection::DetachReports(const RenderSceneSubsystem& world) noexcept {
    for (WorldReportSlot& slot : worldReports_) {
        if (slot.world == &world) {
            slot.world = nullptr;
            return;
        }
    }
}

RenderSceneConnection::WorldReports*
RenderSceneConnection::FindReports(const RenderSceneSubsystem& world) const noexcept {
    for (const WorldReportSlot& slot : worldReports_) {
        if (slot.world == &world) {
            return slot.reports.Get();
        }
    }

    return nullptr;
}

render::RenderPolyteUse
RenderSceneConnection::PolyteUseOf(const RenderSceneSubsystem& world) const noexcept {
    const WorldReports* reports = FindReports(world);
    return reports != nullptr ? reports->polyte.Read(world.SceneId().index)
                              : render::RenderPolyteUse{};
}

render::RenderIdleMovableList
RenderSceneConnection::IdleMovablesOf(const RenderSceneSubsystem& world) const noexcept {
    const WorldReports* reports = FindReports(world);
    return reports != nullptr ? reports->idleMovables.Read(world.SceneId().index)
                              : render::RenderIdleMovableList{};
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

RenderSceneConnection::SlotPool& RenderSceneConnection::PoolOf(RetiringKind kind) noexcept {
    switch (kind) {
    case RetiringKind::Mesh:
    case RetiringKind::SceneMesh:
        return meshSlots_;
    case RetiringKind::SubsurfaceProfile:
        return subsurfaceProfileSlots_;
    case RetiringKind::ToonProfile:
        return toonProfileSlots_;
    case RetiringKind::SpecularProfile:
        return specularProfileSlots_;
    case RetiringKind::SparseVolumeTexture:
    case RetiringKind::SparseVolumeTextureId:
        return sparseVolumeTextureSlots_;
    case RetiringKind::LightmapAtlas:
    case RetiringKind::LaneLightmapAtlas:
        return lightmapAtlasSlots_;
    case RetiringKind::Texture:
    case RetiringKind::Superseded:
        // 연결 id가 없다 — 여기 오면 다른 테이블의 index를 더럽힌다.
        Log::Fatal(LogRenderSceneConnection,
                   "Render scene texture retirement has no id slot to free");
        break;
    case RetiringKind::Material:
        break;
    }

    return materialSlots_;
}

Result<void> RenderSceneConnection::AcquireShared(const RenderMeshKey& mesh,
                                                  const AssetLease* held) noexcept {
    return resources_.AcquireMesh(mesh, held);
}

Result<void> RenderSceneConnection::AcquireShared(const SceneMaterialRef& material,
                                                  const AssetLease*) noexcept {
    // 재지 않는 사용자가 있는 동안의 것은 UseMaterial이 따로 잡는다.
    return AcquireMaterialResource(material, MaterialUserKind::Measured);
}

Result<void> RenderSceneConnection::AcquireMaterialResource(const SceneMaterialRef& material,
                                                            MaterialUserKind kind) noexcept {
    return material.IsRuntime() ? runtimeMaterials_.Acquire(material.runtime, kind)
                                : resources_.AcquireMaterial(material.asset, kind);
}

void RenderSceneConnection::ReleaseMaterialResource(const SceneMaterialRef& material,
                                                    MaterialUserKind kind) noexcept {
    if (material.IsRuntime()) {
        runtimeMaterials_.Release(material.runtime, kind);
    } else {
        resources_.ReleaseMaterial(material.asset, kind);
    }
}

Result<void> RenderSceneConnection::AcquireShared(const RenderLightmapAtlasKey& atlas,
                                                  const AssetLease*) noexcept {
    const AssetId textures[LightmapAtlasTextureCount] = {atlas.coefficients, atlas.skyOcclusion,
                                                         atlas.staticShadow};
    for (usize index = 0; index < LightmapAtlasTextureCount; ++index) {
        if (textures[index].IsNull()) {
            continue;
        }

        if (auto acquired = resources_.AcquireTexture(textures[index], TextureUserKind::Full);
            !acquired) {
            for (usize taken = 0; taken < index; ++taken) {
                if (!textures[taken].IsNull()) {
                    resources_.ReleaseTexture(textures[taken], TextureUserKind::Full);
                }
            }

            return acquired;
        }
    }

    return Result<void>::Success();
}

void RenderSceneConnection::ReleaseShared(const RenderLightmapAtlasKey& atlas) noexcept {
    const AssetId textures[LightmapAtlasTextureCount] = {atlas.coefficients, atlas.skyOcclusion,
                                                         atlas.staticShadow};
    for (const AssetId& texture : textures) {
        if (!texture.IsNull()) {
            resources_.ReleaseTexture(texture, TextureUserKind::Full);
        }
    }
}

void RenderSceneConnection::ReleaseShared(const RenderMeshKey& mesh) noexcept {
    resources_.ReleaseMesh(mesh);
}

void RenderSceneConnection::ReleaseShared(const SceneMaterialRef& material) noexcept {
    ReleaseMaterialResource(material, MaterialUserKind::Measured);
}

AssetId RenderSceneConnection::LoggedAssetOf(const SceneMaterialRef& material) const noexcept {
    return material.IsRuntime() ? runtimeMaterials_.ParentOf(material.runtime) : material.asset;
}

void RenderSceneConnection::OnLastUnuse(const RenderMeshKey& mesh, Retiring& entry) noexcept {
    entry.mesh = mesh;
    entry.kind = RetiringKind::Mesh;
}

void RenderSceneConnection::OnLastUnuse(const RenderLightmapAtlasKey& atlas,
                                        Retiring& entry) noexcept {
    entry.kind = RetiringKind::LightmapAtlas;
    entry.atlas = atlas;
}

void RenderSceneConnection::OnLastUnuse(const SceneMaterialRef& material,
                                        Retiring& entry) noexcept {
    // 머티리얼이 잡은 profile 사용자를 놓는다(자원을 놓기 전, 잡을 때 기록한 목록으로). profile
    // 제거는 이 머티리얼 제거와 같은 BuildFrame이거나(마지막 사용자) 그 뒤에 실린다.
    UnuseProfiles(material);
    // SVT도 같다(렌더러는 머티리얼 제거를 SVT 제거보다 먼저 적용한다).
    UnuseMaterialSparseVolumes(material);
    (void)sentMaterialIds_.Erase(material);
    entry.material = material;
    entry.kind = RetiringKind::Material;
}

template <class Key, class KeyHash>
Result<void> RenderSceneConnection::Use(HashMap<Key, Shared, KeyHash>& table, SlotPool& pool,
                                        const Key& key, SlotHandle& out,
                                        const AssetLease* held) noexcept {
    if (Shared* existing = table.Find(key)) {
        ++existing->users;
        out = existing->slot;
        return Result<void>::Success();
    }

    auto acquired = AcquireShared(key, held);
    if (!acquired) {
        return acquired;
    }

    auto slot = Allocate(pool);
    if (!slot) {
        ReleaseShared(key);
        return Result<void>::Failure(slot.Error());
    }

    Shared shared;
    shared.slot = slot.Value();
    shared.users = 1;
    if (auto inserted = table.Insert(key, shared); !inserted) {
        Free(pool, slot.Value());
        ReleaseShared(key);
        return Result<void>::Failure(inserted.Error());
    }

    out = slot.Value();
    return Result<void>::Success();
}

template <class Key, class KeyHash>
void RenderSceneConnection::Unuse(HashMap<Key, Shared, KeyHash>& table, const Key& key) noexcept {
    // BuildFrame과 Commit 사이에는 게임 코드가 돌지 않는다(실은 추가의 받아들여짐을 모른다 — 계약).
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneConnection,
                   "A render resource was released between BuildFrame and Commit");
    }

    Shared* shared = table.Find(key);
    if (shared == nullptr || --shared->users != 0) {
        return;
    }

    Retiring entry;
    OnLastUnuse(key, entry);
    entry.slot = shared->slot;
    entry.removeNeeded = shared->added;
    (void)table.Erase(key);
    if (!entry.removeNeeded) {
        // 렌더러에 보낸 적이 없다 — 바로 놓는다.
        Free(PoolOf(entry.kind), entry.slot);
        ReleaseResource(entry);
        return;
    }

    if (!releases_.TryPushBack(entry)) {
        Log::Fatal(LogRenderSceneConnection, "Render scene could not queue a resource removal");
    }
}

Result<render::RenderMeshId> RenderSceneConnection::UseMesh(const RenderMeshKey& mesh,
                                                            const AssetLease* held) noexcept {
    SlotHandle slot;
    if (auto used = Use(meshes_, meshSlots_, mesh, slot, held); !used) {
        return Result<render::RenderMeshId>::Failure(used.Error());
    }

    return Result<render::RenderMeshId>::Success(render::RenderMeshId{slot});
}

void RenderSceneConnection::UnuseMesh(const RenderMeshKey& mesh) noexcept {
    Unuse(meshes_, mesh);
}

Result<render::RenderMaterialId>
RenderSceneConnection::UseMaterial(const SceneMaterialRef& material,
                                   MaterialUserKind kind) noexcept {
    if (material.IsNull()) {
        return Result<render::RenderMaterialId>::Success(render::RenderMaterialId{});
    }

    SlotHandle slot;
    if (auto used = Use(materials_, materialSlots_, material, slot); !used) {
        return Result<render::RenderMaterialId>::Failure(used.Error());
    }

    if (kind == MaterialUserKind::Unmeasured) {
        Shared& shared = *materials_.Find(material);
        if (shared.unmeasuredUsers == 0) {
            if (auto acquired = AcquireMaterialResource(material, kind); !acquired) {
                Unuse(materials_, material);
                return Result<render::RenderMaterialId>::Failure(acquired.Error());
            }
        }

        ++shared.unmeasuredUsers;
    }

    return Result<render::RenderMaterialId>::Success(render::RenderMaterialId{slot});
}

void RenderSceneConnection::UnuseMaterial(const SceneMaterialRef& material,
                                          MaterialUserKind kind) noexcept {
    if (material.IsNull()) {
        return;
    }

    // 상주 목표만 바꾸므로 렌더러의 제거를 기다리지 않는다. 자원은 아래 사용자가 아직 잡고 있다.
    Shared* shared = materials_.Find(material);
    if (kind == MaterialUserKind::Unmeasured && shared != nullptr && shared->unmeasuredUsers != 0 &&
        --shared->unmeasuredUsers == 0) {
        ReleaseMaterialResource(material, kind);
    }

    Unuse(materials_, material);
}

Result<void> RenderSceneConnection::UseTexture(AssetId texture) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Shared* existing = textures_.Find(texture)) {
        ++existing->users;
        return Result<void>::Success();
    }

    if (auto acquired = resources_.AcquireTexture(texture, TextureUserKind::Full); !acquired) {
        return acquired;
    }

    Shared shared;
    shared.users = 1;
    if (auto inserted = textures_.Insert(texture, shared); !inserted) {
        resources_.ReleaseTexture(texture, TextureUserKind::Full);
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
    // 렌더러가 아직 handle을 쓸 수 있다 — 다음 받아들여진 packet 뒤 마커가 도달하면 놓는다.
    Retiring entry;
    entry.asset = texture;
    entry.kind = RetiringKind::Texture;
    if (!releases_.TryPushBack(entry)) {
        Log::Fatal(LogRenderSceneConnection, "Render scene could not queue a texture release");
    }
}

bool RenderSceneConnection::FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept {
    return resources_.FindTexture(texture, TextureUserKind::Full, out);
}

uint64 RenderSceneConnection::TextureContentEpoch() const noexcept {
    return resources_.TextureContentEpoch();
}

Result<render::RenderHandle>
RenderSceneConnection::CreateLaneTexture(const graphics::TextureDesc& desc,
                                         Span<const uint8> pixels) noexcept {
    if (pixels.Size() != graphics::TextureDataBytes(desc)) {
        return Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto blob = render::RenderBlob::TryAllocate(allocator_, pixels.Size());
    if (!blob) {
        return Result<render::RenderHandle>::Failure(blob.Error());
    }

    platform::MemoryCopy(blob.Value().MutableView().Data(), pixels.Data(), pixels.Size());
    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return Result<render::RenderHandle>::Failure(handle.Error());
    }

    // 쿠킹 텍스처와 같은 lane 작업으로 만든다(생성 실패는 handle Failed — 렌더러가 대체로 그린다).
    render::CookedTextureUpload upload;
    upload.handle = handle.Value();
    upload.desc = desc;
    upload.pixels = Move(blob.Value());
    if (auto posted = lane_.PostResource(Move(upload), &render::CreateCookedTextureOnLane);
        !posted) {
        (void)lane_.Retire(handle.Value());
        return Result<render::RenderHandle>::Failure(posted.Error());
    }

    return Result<render::RenderHandle>::Success(handle.Value());
}

Result<void> RenderSceneConnection::UpdateLaneTextureRegion(render::RenderHandle texture,
                                                            uint32 mipLevel,
                                                            const graphics::TextureRegion2D& region,
                                                            uint64 sourceRowPitch,
                                                            Span<const uint8> pixels) noexcept {
    auto blob = render::RenderBlob::TryAllocate(allocator_, pixels.Size());
    if (!blob) {
        return Result<void>::Failure(blob.Error());
    }

    platform::MemoryCopy(blob.Value().MutableView().Data(), pixels.Data(), pixels.Size());
    auto updated =
        lane_.UpdateTextureRegion(texture, mipLevel, region, sourceRowPitch, Move(blob.Value()));
    if (updated) {
        runtimeMaterials_.NoteLaneTextureContent(texture);
    }

    return updated;
}

Result<void>
RenderSceneConnection::DrawTerrainTarget(render::TerrainTargetDrawing&& drawing) noexcept {
    return lane_.PostResource(Move(drawing), &render::DrawTerrainTargetOnLane);
}

void RenderSceneConnection::RetireLaneTexture(render::RenderHandle texture) noexcept {
    if (auto retired = lane_.Retire(texture); !retired) {
        Log::Warning(LogRenderSceneConnection, "Lane texture could not be retired: {Error}",
                     ErrorCodeName(retired.Error()));
    }
}

bool RenderSceneConnection::UsesAssetManager(const AssetManager& manager) const noexcept {
    return resources_.UsesAssetManager(manager);
}

bool RenderSceneConnection::FindMesh(const RenderMeshKey& mesh,
                                     MeshRenderInfo& out) const noexcept {
    return resources_.FindMesh(mesh, out);
}

bool RenderSceneConnection::FindMaterial(const SceneMaterialRef& material,
                                         MaterialRenderInfo& out) const noexcept {
    return material.IsRuntime() ? runtimeMaterials_.Find(material.runtime, out)
                                : resources_.FindMaterial(material.asset, out);
}

void RenderSceneConnection::NoteMaterialRemoved(usize index) noexcept {
    const Retiring& entry = releases_[index];
    if (entry.kind != RetiringKind::Material || !entry.material.IsRuntime() ||
        materials_.Find(entry.material) != nullptr) {
        return;
    }

    // 놓은 뒤 다시 썼다가 또 놓았으면 마지막 것이 알린다. 적은 차례라 뒤에만 있다.
    for (usize later = index + 1; later < releases_.Size(); ++later) {
        if (releases_[later].kind == RetiringKind::Material &&
            releases_[later].material == entry.material) {
            return;
        }
    }

    runtimeMaterials_.MarkRemoved(entry.material.runtime);
}

void RenderSceneConnection::ReleaseResource(const Retiring& entry) noexcept {
    switch (entry.kind) {
    case RetiringKind::Texture:
        resources_.ReleaseTexture(entry.asset, TextureUserKind::Full);
        break;
    case RetiringKind::Mesh:
        resources_.ReleaseMesh(entry.mesh);
        break;
    case RetiringKind::SceneMesh:
        RetireSceneMeshBuffer(entry.sceneMesh->buffer);
        break;
    case RetiringKind::Material:
        ReleaseShared(entry.material);
        break;
    case RetiringKind::SparseVolumeTexture:
        resources_.ReleaseSparseVolumeTexture(entry.asset);
        break;
    case RetiringKind::LightmapAtlas:
        ReleaseShared(entry.atlas);
        break;
    case RetiringKind::LaneLightmapAtlas:
        RetireLaneAtlasTextures(entry.laneAtlas);
        break;
    case RetiringKind::Superseded:
        resources_.ReleaseRetired(entry.superseded);
        break;
    case RetiringKind::SubsurfaceProfile:
    case RetiringKind::SparseVolumeTextureId:
    case RetiringKind::ToonProfile:
    case RetiringKind::SpecularProfile:
        break;
    }
}

Result<render::RenderSparseVolumeTextureId>
RenderSceneConnection::UseSparseVolumeTexture(AssetId svt) noexcept {
    using Used = Result<render::RenderSparseVolumeTextureId>;
    if (svt.IsNull()) {
        return Used::Failure(ErrorCode::InvalidArgument);
    }

    if (Shared* existing = sparseVolumeTextures_.Find(svt)) {
        ++existing->users;
        return Used::Success(render::RenderSparseVolumeTextureId{existing->slot});
    }

    if (auto acquired = resources_.AcquireSparseVolumeTexture(svt); !acquired) {
        return Used::Failure(acquired.Error());
    }

    auto slot = Allocate(sparseVolumeTextureSlots_);
    if (!slot) {
        resources_.ReleaseSparseVolumeTexture(svt);
        return Used::Failure(slot.Error());
    }

    Shared shared;
    shared.slot = slot.Value();
    shared.users = 1;
    if (auto inserted = sparseVolumeTextures_.Insert(svt, shared); !inserted) {
        Free(sparseVolumeTextureSlots_, slot.Value());
        resources_.ReleaseSparseVolumeTexture(svt);
        return Used::Failure(inserted.Error());
    }

    return Used::Success(render::RenderSparseVolumeTextureId{slot.Value()});
}

void RenderSceneConnection::UnuseSparseVolumeTexture(AssetId svt) noexcept {
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneConnection,
                   "A render sparse volume texture was released between BuildFrame and Commit");
    }

    Shared* shared = sparseVolumeTextures_.Find(svt);
    if (shared == nullptr || --shared->users != 0) {
        return;
    }

    Retiring entry;
    entry.asset = svt;
    entry.kind = RetiringKind::SparseVolumeTexture;
    entry.slot = shared->slot;
    entry.removeNeeded = shared->added;
    (void)sparseVolumeTextures_.Erase(svt);
    if (!entry.removeNeeded) {
        // 렌더러에 보낸 적이 없다 — 바로 놓는다.
        Free(sparseVolumeTextureSlots_, entry.slot);
        ReleaseResource(entry);
        return;
    }

    if (!releases_.TryPushBack(entry)) {
        Log::Fatal(LogRenderSceneConnection,
                   "Render scene could not queue a sparse volume texture removal");
    }
}

bool RenderSceneConnection::FindSparseVolumeTexture(
    AssetId svt, SparseVolumeTextureRenderInfo& out) const noexcept {
    return resources_.FindSparseVolumeTexture(svt, out);
}

Result<render::RenderLightmapAtlasId>
RenderSceneConnection::UseLightmapAtlas(const RenderLightmapAtlasKey& atlas) noexcept {
    using Used = Result<render::RenderLightmapAtlasId>;
    if (atlas.IsNull()) {
        return Used::Failure(ErrorCode::InvalidArgument);
    }

    SlotHandle slot;
    const usize count = lightmapAtlases_.Count();
    if (auto used = Use(lightmapAtlases_, lightmapAtlasSlots_, atlas, slot); !used) {
        return Used::Failure(used.Error());
    }

    lightmapAtlasRevision_ += lightmapAtlases_.Count() != count ? 1u : 0u;
    return Used::Success(render::RenderLightmapAtlasId{slot});
}

void RenderSceneConnection::UnuseLightmapAtlas(const RenderLightmapAtlasKey& atlas) noexcept {
    const usize count = lightmapAtlases_.Count();
    Unuse(lightmapAtlases_, atlas);
    lightmapAtlasRevision_ += lightmapAtlases_.Count() != count ? 1u : 0u;
}

Result<render::RenderVolumeLightmapId> RenderSceneConnection::AllocateVolumeLightmap() noexcept {
    using Allocated = Result<render::RenderVolumeLightmapId>;
    if (auto reserved =
            volumeReleases_.TryReserve(volumeReleases_.Size() + liveVolumeLightmaps_ + 1);
        !reserved) {
        return Allocated::Failure(reserved.Error());
    }

    auto slot = Allocate(volumeLightmapSlots_);
    if (!slot) {
        return Allocated::Failure(slot.Error());
    }

    ++liveVolumeLightmaps_;
    return Allocated::Success(render::RenderVolumeLightmapId{slot.Value()});
}

void RenderSceneConnection::RetireVolumeLightmap(render::RenderVolumeLightmapId id,
                                                 UniquePtr<RenderVolumeLightmapHold> hold,
                                                 bool wasSent) noexcept {
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneConnection, "RenderSceneConnection::RetireVolumeLightmap called "
                                             "between BuildFrame and Commit");
    }

    --liveVolumeLightmaps_;
    if (!wasSent) {
        Free(volumeLightmapSlots_, id.slot);
        return;
    }

    VolumeRelease release;
    release.slot = id.slot;
    release.hold = Move(hold);
    // AllocateVolumeLightmap이 자리를 잡아 두었다.
    const bool pushed = volumeReleases_.TryPushBack(Move(release)).IsOk();
    ROCKS_ASSERT(pushed);
    (void)pushed;
}

void RenderSceneConnection::MarkVolumeReleases() noexcept {
    bool isMarkerNeeded = false;
    for (const VolumeRelease& release : volumeReleases_) {
        isMarkerNeeded = isMarkerNeeded || !release.markerSet;
    }

    if (!isMarkerNeeded) {
        return;
    }

    auto marker = lane_.PostMarker();
    if (!marker) {
        // lane이 멈췄다(종료) — 그 뒤로 렌더 작업이 없다.
        FreeVolumeReleases(true);
        return;
    }

    for (VolumeRelease& release : volumeReleases_) {
        if (!release.markerSet) {
            release.marker = marker.Value();
            release.markerSet = true;
        }
    }
}

void RenderSceneConnection::FreeVolumeReleases(bool all) noexcept {
    usize kept = 0;
    for (usize index = 0; index < volumeReleases_.Size(); ++index) {
        VolumeRelease& release = volumeReleases_[index];
        if (all || (release.markerSet && lane_.IsReached(release.marker))) {
            Free(volumeLightmapSlots_, release.slot);
            continue;
        }

        if (kept != index) {
            volumeReleases_[kept] = Move(release);
        }

        ++kept;
    }

    while (volumeReleases_.Size() > kept) {
        (void)volumeReleases_.TryPopBack();
    }
}

RenderLightmapAtlasState
RenderSceneConnection::LightmapAtlasState(const RenderLightmapAtlasKey& atlas) const noexcept {
    if (lightmapAtlases_.Find(atlas) == nullptr) {
        return RenderLightmapAtlasState::Unknown;
    }

    RenderLightmapAtlasState state = RenderLightmapAtlasState::Ready;
    const AssetId textures[LightmapAtlasTextureCount] = {atlas.coefficients, atlas.skyOcclusion,
                                                         atlas.staticShadow};
    for (const AssetId& texture : textures) {
        if (texture.IsNull()) {
            continue;
        }

        TextureRenderInfo info;
        if (!resources_.FindTexture(texture, TextureUserKind::Full, info) ||
            info.state == TextureRenderState::Failed ||
            info.state == TextureRenderState::CpuPlaceholder) {
            return RenderLightmapAtlasState::Failed;
        }

        if (info.state != TextureRenderState::Ready) {
            state = RenderLightmapAtlasState::Loading;
        }
    }

    return state;
}

render::RenderLightmapAtlasDesc
RenderSceneConnection::MakeLightmapAtlasDesc(const RenderLightmapAtlasKey& atlas) const noexcept {
    const auto reference = [this](AssetId texture) noexcept {
        TextureRenderInfo info;
        return !texture.IsNull() && resources_.FindTexture(texture, TextureUserKind::Full, info)
                   ? render::RenderTextureRef{info.handle.slot}
                   : render::RenderTextureRef{};
    };
    render::RenderLightmapAtlasDesc desc;
    TextureRenderInfo coefficients;
    if (resources_.FindTexture(atlas.coefficients, TextureUserKind::Full, coefficients)) {
        // 계수 텍스처는 X × 2Y다. 크기는 쿠킹한 mip 0의 것이라 스트리밍과 무관하다.
        desc.width = coefficients.width;
        desc.height = coefficients.height / LightmapCoefficientHalves;
    }

    desc.coefficients = reference(atlas.coefficients);
    desc.skyOcclusion = reference(atlas.skyOcclusion);
    desc.staticShadow = reference(atlas.staticShadow);
    desc.highQuality = atlas.highQuality;
    return desc;
}

bool RenderSceneConnection::UsesSparseVolumeTexture(AssetId svt) const noexcept {
    return sparseVolumeTextures_.Find(svt) != nullptr;
}

bool RenderSceneConnection::FindSendableSparseVolumeTexture(
    AssetId svt, render::RenderSparseVolumeTextureId& out) const noexcept {
    const Shared* shared = sparseVolumeTextures_.Find(svt);
    if (shared == nullptr || !(shared->added || shared->addInFlight)) {
        return false;
    }

    out = render::RenderSparseVolumeTextureId{shared->slot};
    return true;
}

void RenderSceneConnection::NoteStreamedAddsSent() noexcept {
    meshes_.ForEach([this](const RenderMeshKey& mesh, const Shared& shared) noexcept {
        if (shared.addInFlight) {
            resources_.NoteMeshAddSent(mesh);
        }
    });
    sparseVolumeTextures_.ForEach([this](const AssetId& asset, const Shared& shared) noexcept {
        if (shared.addInFlight) {
            resources_.NoteSparseVolumeTextureAddSent(asset);
        }
    });
}

template <class Value>
Result<void> RenderSceneConnection::UseProfile(ProfileTable<Value>& table, SlotPool& pool,
                                               AssetId profile, const Value& value,
                                               bool refresh) noexcept {
    if (ProfileShared<Value>* existing = table.Find(profile)) {
        ++existing->shared.users;
        if (refresh) {
            existing->value = value;
            existing->updateNeeded = existing->shared.added;
        }

        return Result<void>::Success();
    }

    auto slot = Allocate(pool);
    if (!slot) {
        return Result<void>::Failure(slot.Error());
    }

    ProfileShared<Value> entry;
    entry.shared.slot = slot.Value();
    entry.shared.users = 1;
    entry.value = value;
    if (auto inserted = table.Insert(profile, Move(entry)); !inserted) {
        Free(pool, slot.Value());
        return Result<void>::Failure(inserted.Error());
    }

    return Result<void>::Success();
}

template <class Value>
Result<void> RenderSceneConnection::UseProfileSet(ProfileTable<Value>& table, SlotPool& pool,
                                                  Span<const AssetId> assets,
                                                  Span<const Value> values, AssetId override,
                                                  const Value* overrideValue, bool refresh,
                                                  ProfileUse& record) noexcept {
    if (auto reserved = record.slots.TryReserve(assets.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < assets.Size(); ++index) {
        if (auto used = UseProfile(table, pool, assets[index], values[index], refresh); !used) {
            return used;
        }

        (void)record.slots.TryPushBack(assets[index]);
    }

    if (override.IsNull()) {
        return Result<void>::Success();
    }

    auto used = UseProfile(table, pool, override, *overrideValue, refresh);
    if (used) {
        record.override = override;
    }

    return used;
}

Result<void> RenderSceneConnection::UseProfiles(const SceneMaterialRef& material,
                                                const MaterialRenderInfo& info) noexcept {
    // 자리를 먼저 잡는다 — 새것을 모두 잡은 뒤에는 실패하지 않는다.
    const bool refresh = materialProfiles_.Find(material) != nullptr;
    if (!refresh) {
        auto inserted = materialProfiles_.Insert(material, MaterialProfiles(allocator_));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    MaterialProfiles record(allocator_);
    auto used =
        UseProfileSet(subsurfaceProfiles_, subsurfaceProfileSlots_, info.subsurfaceProfileAssets,
                      info.subsurfaceProfileSettings, info.subsurfaceProfileOverride,
                      info.subsurfaceProfileOverrideSettings, refresh, record.subsurface);
    if (used) {
        used = UseProfileSet(toonProfiles_, toonProfileSlots_, info.toonProfileAssets,
                             info.toonProfiles, info.toonProfileOverride,
                             info.toonProfileOverrideData, refresh, record.toon);
    }

    if (used) {
        used = UseProfileSet(specularProfiles_, specularProfileSlots_, info.specularProfileAssets,
                             info.specularProfiles, info.specularProfileOverride,
                             info.specularProfileOverrideData, refresh, record.specular);
    }

    if (!used) {
        UnuseProfileRecord(record);
        if (!refresh) {
            (void)materialProfiles_.Erase(material);
        }

        return used;
    }

    // 새것을 모두 잡았다 — 이제 옛것을 놓는다(둘 다 쓰는 profile은 사용자가 0이 되지 않는다).
    MaterialProfiles& held = *materialProfiles_.Find(material);
    const MaterialProfiles old = Move(held);
    held = Move(record);
    UnuseProfileRecord(old);
    return used;
}

void RenderSceneConnection::UnuseProfileRecord(const MaterialProfiles& record) noexcept {
    UnuseProfileSet(subsurfaceProfiles_, RetiringKind::SubsurfaceProfile, record.subsurface);
    UnuseProfileSet(toonProfiles_, RetiringKind::ToonProfile, record.toon);
    UnuseProfileSet(specularProfiles_, RetiringKind::SpecularProfile, record.specular);
}

void RenderSceneConnection::RefreshProfileTextures(AssetId material) noexcept {
    MaterialRenderInfo info;
    if (!resources_.FindMaterial(material, info)) {
        return;
    }

    const auto refreshToon = [this](AssetId profile, const ToonProfileRenderData& fresh) noexcept {
        auto* entry = toonProfiles_.Find(profile);
        if (entry == nullptr) {
            return;
        }

        // 보내는 값은 다른 머티리얼의 복사본일 수 있다. 같은 텍스처를 가리키는 패턴만 옮긴다.
        ToonProfileRenderData& held = *entry->value;
        for (uint32 pattern = 0; pattern < ToonProfileRenderData::PatternCount; ++pattern) {
            if (held.patternAssets[pattern] == fresh.patternAssets[pattern]) {
                held.patterns[pattern] = fresh.patterns[pattern];
            }
        }

        entry->updateNeeded = entry->shared.added;
    };
    for (usize index = 0; index < info.toonProfileAssets.Size(); ++index) {
        refreshToon(info.toonProfileAssets[index], *info.toonProfiles[index]);
    }

    if (!info.toonProfileOverride.IsNull()) {
        refreshToon(info.toonProfileOverride, **info.toonProfileOverrideData);
    }

    const auto refreshSpecular = [this](AssetId profile,
                                        const SpecularProfileRenderData& fresh) noexcept {
        auto* entry = specularProfiles_.Find(profile);
        if (entry == nullptr) {
            return;
        }

        SpecularProfileRenderData& held = *entry->value;
        if (held.textureAsset == fresh.textureAsset) {
            held.texture = fresh.texture;
        }

        entry->updateNeeded = entry->shared.added;
    };
    for (usize index = 0; index < info.specularProfileAssets.Size(); ++index) {
        refreshSpecular(info.specularProfileAssets[index], *info.specularProfiles[index]);
    }

    if (!info.specularProfileOverride.IsNull()) {
        refreshSpecular(info.specularProfileOverride, **info.specularProfileOverrideData);
    }
}

void RenderSceneConnection::UnuseProfiles(const SceneMaterialRef& material) noexcept {
    const MaterialProfiles* record = materialProfiles_.Find(material);
    if (record == nullptr) {
        return;
    }

    UnuseProfileRecord(*record);
    (void)materialProfiles_.Erase(material);
}

template <class Value>
void RenderSceneConnection::UnuseProfileSet(ProfileTable<Value>& table, RetiringKind kind,
                                            const ProfileUse& record) noexcept {
    for (const AssetId profile : record.slots) {
        UnuseProfile(table, kind, profile);
    }

    if (!record.override.IsNull()) {
        UnuseProfile(table, kind, record.override);
    }
}

template <class Value>
void RenderSceneConnection::UnuseProfile(ProfileTable<Value>& table, RetiringKind kind,
                                         AssetId profile) noexcept {
    ProfileShared<Value>* entry = table.Find(profile);
    if (entry == nullptr || --entry->shared.users != 0) {
        return;
    }

    Retiring retiring;
    retiring.asset = profile;
    retiring.slot = entry->shared.slot;
    retiring.kind = kind;
    retiring.removeNeeded = entry->shared.added;
    (void)table.Erase(profile);
    if (!retiring.removeNeeded) {
        // 렌더러에 보낸 적이 없다 — id index를 바로 다시 쓴다.
        Free(PoolOf(kind), retiring.slot);
        return;
    }

    if (!releases_.TryPushBack(retiring)) {
        Log::Fatal(LogRenderSceneConnection,
                   "Render scene could not queue a material profile removal");
    }
}

uint32 RenderSceneConnection::SubsurfaceProfileUsers(AssetId profile) const noexcept {
    const auto* entry = subsurfaceProfiles_.Find(profile);
    return entry != nullptr ? entry->shared.users : 0u;
}

Result<void> RenderSceneConnection::CopyTextures(FrameArena& arena,
                                                 render::RenderMaterialDesc& desc) noexcept {
    // 캐시는 텍스처의 새 판이 오면 handle·크기 표를 제자리에서 바꾼다. 앞 packet을 읽는 렌더 lane과
    // 겹치지 않게 packet의 것으로 복사한다.
    auto textures = arena.TryNewArray<render::RenderTextureRef>(desc.textures.Size());
    if (!textures) {
        return Result<void>::Failure(textures.Error());
    }

    for (usize index = 0; index < desc.textures.Size(); ++index) {
        textures.Value()[index] = desc.textures[index];
    }

    auto extents = arena.TryNewArray<render::RenderTextureExtent>(desc.textureExtents.Size());
    if (!extents) {
        return Result<void>::Failure(extents.Error());
    }

    for (usize index = 0; index < desc.textureExtents.Size(); ++index) {
        extents.Value()[index] = desc.textureExtents[index];
    }

    desc.textures =
        Span<const render::RenderTextureRef>(textures.Value().Data(), desc.textures.Size());
    desc.textureExtents =
        Span<const render::RenderTextureExtent>(extents.Value().Data(), desc.textureExtents.Size());
    return Result<void>::Success();
}

uint32 RenderSceneConnection::ToonProfileUsers(AssetId profile) const noexcept {
    const auto* entry = toonProfiles_.Find(profile);
    return entry != nullptr ? entry->shared.users : 0u;
}

uint32 RenderSceneConnection::SpecularProfileUsers(AssetId profile) const noexcept {
    const auto* entry = specularProfiles_.Find(profile);
    return entry != nullptr ? entry->shared.users : 0u;
}

template <class Id, class Value>
Result<void> RenderSceneConnection::FillProfileSetIds(FrameArena& arena,
                                                      const ProfileTable<Value>& table,
                                                      const ProfileUse* record, Span<const Id>& ids,
                                                      uint32& count, Id& override) const noexcept {
    const usize slots = record != nullptr ? record->slots.Size() : 0;
    auto filled = arena.TryNewArray<Id>(slots);
    if (!filled) {
        return Result<void>::Failure(filled.Error());
    }

    // 기록한 profile은 사용자가 있어 테이블에 있다(없으면 null id — 렌더러가 계약 위반으로 알린다).
    const auto idOf = [&table](AssetId profile) noexcept {
        const ProfileShared<Value>* entry = table.Find(profile);
        return entry != nullptr ? Id{entry->shared.slot} : Id{};
    };
    for (usize index = 0; index < slots; ++index) {
        filled.Value()[index] = idOf(record->slots[index]);
    }

    ids = Span<const Id>(filled.Value().Data(), slots);
    count = static_cast<uint32>(slots);
    override = record != nullptr && !record->override.IsNull() ? idOf(record->override) : Id{};
    return Result<void>::Success();
}

Result<void>
RenderSceneConnection::FillProfileIds(FrameArena& arena, const SceneMaterialRef& material,
                                      render::RenderMaterialDesc& desc) const noexcept {
    const MaterialProfiles* record = materialProfiles_.Find(material);
    auto filled = FillProfileSetIds(
        arena, subsurfaceProfiles_, record != nullptr ? &record->subsurface : nullptr,
        desc.subsurfaceProfiles, desc.subsurfaceProfileCount, desc.subsurfaceProfileOverride);
    if (filled) {
        filled =
            FillProfileSetIds(arena, toonProfiles_, record != nullptr ? &record->toon : nullptr,
                              desc.toonProfiles, desc.toonProfileCount, desc.toonProfileOverride);
    }

    if (filled) {
        filled = FillProfileSetIds(
            arena, specularProfiles_, record != nullptr ? &record->specular : nullptr,
            desc.specularProfiles, desc.specularProfileCount, desc.specularProfileOverride);
    }

    return filled;
}

Result<void>
RenderSceneConnection::UseMaterialSparseVolumes(const SceneMaterialRef& material,
                                                const MaterialRenderInfo& info) noexcept {
    // 목록과 자리를 먼저 잡는다 — 그 뒤에는 실패가 칸마다 null로 끝난다.
    Array<AssetId> slots(allocator_);
    if (auto copied = slots.TryAppend(info.sparseVolumeTextureAssets); !copied) {
        return copied;
    }

    if (materialSparseVolumes_.Find(material) == nullptr) {
        auto inserted = materialSparseVolumes_.Insert(material, Array<AssetId>(allocator_));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    for (AssetId& svt : slots) {
        if (svt.IsNull()) {
            continue;
        }

        if (auto used = UseSparseVolumeTexture(svt); !used) {
            Log::Warning(LogRenderSceneConnection,
                         "Render material {Asset} draws without sparse volume texture {Texture}: "
                         "{Error}",
                         LoggedAssetOf(material), svt, ErrorCodeName(used.Error()));
            svt = AssetId{};
        }
    }

    // 새것을 모두 잡은 다음 옛것을 놓는다(둘 다 쓰는 SVT는 사용자가 0이 되지 않는다).
    Array<AssetId>& held = *materialSparseVolumes_.Find(material);
    const Array<AssetId> old = Move(held);
    held = Move(slots);
    for (const AssetId svt : old) {
        if (!svt.IsNull()) {
            UnuseSparseVolumeTexture(svt);
        }
    }

    return Result<void>::Success();
}

void RenderSceneConnection::UnuseMaterialSparseVolumes(const SceneMaterialRef& material) noexcept {
    const Array<AssetId>* slots = materialSparseVolumes_.Find(material);
    if (slots == nullptr) {
        return;
    }

    for (const AssetId svt : *slots) {
        if (!svt.IsNull()) {
            UnuseSparseVolumeTexture(svt);
        }
    }

    (void)materialSparseVolumes_.Erase(material);
}

bool RenderSceneConnection::MaterialSparseVolumesSettled(
    const SceneMaterialRef& material) const noexcept {
    const Array<AssetId>* slots = materialSparseVolumes_.Find(material);
    if (slots == nullptr) {
        return true;
    }

    for (const AssetId svt : *slots) {
        render::RenderSparseVolumeTextureId id;
        if (svt.IsNull() || FindSendableSparseVolumeTexture(svt, id)) {
            continue;
        }

        SparseVolumeTextureRenderInfo info;
        if (!resources_.FindSparseVolumeTexture(svt, info) ||
            info.state != SparseVolumeTextureRenderState::Failed) {
            return false;
        }
    }

    return true;
}

Result<void>
RenderSceneConnection::FillSparseVolumeIds(FrameArena& arena, const SceneMaterialRef& material,
                                           render::RenderMaterialDesc& desc) const noexcept {
    const Array<AssetId>* slots = materialSparseVolumes_.Find(material);
    const usize count = slots != nullptr ? slots->Size() : 0;
    auto ids = arena.TryNewArray<render::RenderSparseVolumeTextureId>(count);
    if (!ids) {
        return Result<void>::Failure(ids.Error());
    }

    for (usize index = 0; index < count; ++index) {
        // 실을 수 없는 칸(없음·Failed)은 null이다(렌더러의 없음 binding — 0 샘플).
        ids.Value()[index] = render::RenderSparseVolumeTextureId{};
        (void)FindSendableSparseVolumeTexture((*slots)[index], ids.Value()[index]);
    }

    desc.sparseVolumeTextures =
        Span<const render::RenderSparseVolumeTextureId>(ids.Value().Data(), count);
    desc.referencedSparseVolumeTextureCount = static_cast<uint32>(count);
    return Result<void>::Success();
}

Result<void>
RenderSceneConnection::KeepMaterialIds(const SceneMaterialRef& material,
                                       const render::RenderMaterialDesc& desc) noexcept {
    // 값을 따로 보내는 것은 런타임 머티리얼뿐이다. 목록이 없으면 기록도 없다.
    const bool empty = desc.subsurfaceProfiles.IsEmpty() && desc.toonProfiles.IsEmpty() &&
                       desc.specularProfiles.IsEmpty() && desc.sparseVolumeTextures.IsEmpty() &&
                       desc.subsurfaceProfileOverride.IsNull() &&
                       desc.toonProfileOverride.IsNull() && desc.specularProfileOverride.IsNull();
    MaterialIdRecord* record = sentMaterialIds_.Find(material);
    if (!material.IsRuntime() || (empty && record == nullptr)) {
        return Result<void>::Success();
    }

    if (record == nullptr) {
        auto inserted = sentMaterialIds_.Insert(material, MaterialIdRecord(allocator_));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        record = sentMaterialIds_.Find(material);
    }

    MaterialIds& next = record->next;
    next.subsurfaceProfiles.Clear();
    next.toonProfiles.Clear();
    next.specularProfiles.Clear();
    next.sparseVolumeTextures.Clear();
    next.subsurfaceProfileOverride = desc.subsurfaceProfileOverride;
    next.toonProfileOverride = desc.toonProfileOverride;
    next.specularProfileOverride = desc.specularProfileOverride;
    auto kept = next.subsurfaceProfiles.TryAppend(desc.subsurfaceProfiles);
    if (kept) {
        kept = next.toonProfiles.TryAppend(desc.toonProfiles);
    }

    if (kept) {
        kept = next.specularProfiles.TryAppend(desc.specularProfiles);
    }

    if (kept) {
        kept = next.sparseVolumeTextures.TryAppend(desc.sparseVolumeTextures);
    }

    return kept;
}

Result<void> RenderSceneConnection::FillSentIds(FrameArena& arena, const SceneMaterialRef& material,
                                                render::RenderMaterialDesc& desc) const noexcept {
    const MaterialIdRecord* record = sentMaterialIds_.Find(material);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    // 기록은 렌더 lane이 packet을 읽는 동안 바뀔 수 있어 복사본을 싣는다.
    const MaterialIds& sent = record->sent;
    desc.subsurfaceProfileOverride = sent.subsurfaceProfileOverride;
    desc.toonProfileOverride = sent.toonProfileOverride;
    desc.specularProfileOverride = sent.specularProfileOverride;
    auto copied = CopyIds(arena, sent.subsurfaceProfiles, desc.subsurfaceProfiles);
    if (copied) {
        copied = CopyIds(arena, sent.toonProfiles, desc.toonProfiles);
    }

    if (copied) {
        copied = CopyIds(arena, sent.specularProfiles, desc.specularProfiles);
    }

    if (copied) {
        copied = CopyIds(arena, sent.sparseVolumeTextures, desc.sparseVolumeTextures);
    }

    return copied;
}

void RenderSceneConnection::ClearInFlight() noexcept {
    contentEpochCarried_ = false;
    meshes_.ForEach(
        [](const RenderMeshKey&, Shared& shared) noexcept { shared.addInFlight = false; });
    materials_.ForEach([](const SceneMaterialRef&, Shared& shared) noexcept {
        shared.addInFlight = false;
        shared.replaceInFlight = false;
        shared.updateInFlight = false;
    });
    const auto clearProfile = [](const AssetId&, auto& entry) noexcept {
        entry.shared.addInFlight = false;
        entry.updateInFlight = false;
    };
    subsurfaceProfiles_.ForEach(clearProfile);
    toonProfiles_.ForEach(clearProfile);
    specularProfiles_.ForEach(clearProfile);
    sparseVolumeTextures_.ForEach(
        [](const AssetId&, Shared& shared) noexcept { shared.addInFlight = false; });
    lightmapAtlases_.ForEach([](const RenderLightmapAtlasKey&, Shared& shared) noexcept {
        shared.addInFlight = false;
        shared.replaceInFlight = false;
    });
    for (LaneLightmapAtlas& atlas : laneAtlases_) {
        atlas.addInFlight = false;
    }

    CommitSceneMeshes(false);
}

void RenderSceneConnection::MarkRetiring() noexcept {
    auto marker = lane_.PostMarker();
    if (!marker && marker.Error() != ErrorCode::ShuttingDown) {
        return;
    }

    if (marker) {
        runtimeMaterials_.MarkRetired(marker.Value());
    } else {
        runtimeMaterials_.DropUnmarkedRetired();
    }

    usize kept = 0;
    for (usize index = 0; index < releases_.Size(); ++index) {
        Retiring& entry = releases_[index];
        if (entry.markerNeeded && !marker) {
            // lane이 멈췄다(종료). 그 뒤로 렌더 작업이 없으므로 바로 놓는다.
            NoteMaterialRemoved(index);
            ReleaseResource(entry);
            continue;
        }

        if (entry.markerNeeded) {
            entry.markerNeeded = false;
            entry.marker = marker.Value();
            entry.markerSet = true;
        }

        releases_[kept++] = releases_[index];
    }

    (void)releases_.TryResize(kept);
}

void RenderSceneConnection::Update() noexcept {
    usize kept = 0;
    for (usize index = 0; index < releases_.Size(); ++index) {
        const Retiring& entry = releases_[index];
        if (entry.markerSet && lane_.IsReached(entry.marker)) {
            NoteMaterialRemoved(index);
            ReleaseResource(entry);
            continue;
        }

        releases_[kept++] = releases_[index];
    }

    (void)releases_.TryResize(kept);
    FreeVolumeReleases(false);
    runtimeMaterials_.ReleaseReached(lane_);
    // Stop 뒤에는 기본 머티리얼을 놓는 중이라 준비 판정을 하지 않는다.
    if (!started_ || stopping_) {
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

    const RenderSceneShaderReadiness readiness = ShaderReadiness();
    if (IsRenderSceneShaderFatal(readiness) && !shaderFatalReported_) {
        shaderFatalReported_ = true;
        Log::Fatal(LogRenderSceneConnection,
                   "The shader bundle of the engine default material {Asset} cannot be provided "
                   "({Readiness}: {Reason}); render scenes would wait forever",
                   EngineDefaultSurfaceMaterialId, RenderSceneShaderReadinessName(readiness),
                   StringView(readiness == RenderSceneShaderReadiness::NoArtifact
                                  ? "the content was not cooked for the shader format of this "
                                    "graphics backend"
                                  : "the shader provider does not have it"));
    }
}

RenderSceneShaderReadiness RenderSceneConnection::ShaderReadiness() const noexcept {
    return ShaderReadinessOf(EngineDefaultSurfaceMaterialId);
}

RenderSceneShaderReadiness
RenderSceneConnection::ShaderReadinessOf(const SceneMaterialRef& material) const noexcept {
    MaterialRenderInfo info;
    const bool ready = FindMaterial(material, info) && info.state == MaterialRenderState::Ready;
    return JudgeMaterialShaderReadiness(shaderHost_, ready ? info.desc : nullptr);
}

bool RenderSceneConnection::IsWaitingForMaterialShaders() const noexcept {
    if (shaderHost_ == nullptr) {
        return false;
    }

    // 판정 뒤에 그 새 판이 사라졌으면 기다리지 않는다.
    bool waiting = nextWaitsForShaders_ && resources_.HasReadyNext();
    materials_.ForEach([&](const SceneMaterialRef& material, const Shared&) noexcept {
        MaterialRenderInfo info;
        waiting = waiting || (FindMaterial(material, info) && info.desc != nullptr &&
                              info.state == MaterialRenderState::Ready &&
                              JudgeMaterialShaderReadiness(shaderHost_, info.desc) ==
                                  RenderSceneShaderReadiness::Waiting);
    });
    return waiting;
}

uint32 RenderSceneConnection::MaxSceneInstances() const noexcept {
    const graphics::DeviceLimits& limits = lane_.Caps().limits;
    return render::SceneInstanceLimit(limits.texelBufferElements, limits.bufferBytes);
}

uint64 RenderSceneConnection::ShaderLibraryRevision() const noexcept {
    const render::ShaderProvider* provider =
        shaderHost_ != nullptr ? shaderHost_->Provider() : nullptr;
    if (provider == nullptr ||
        shaderHost_->ProjectBundles().Source() != render::ProjectBundleSource::Provider) {
        return 0;
    }

    char format[shader::MaxShaderFormatIdBytes];
    shaderHost_->ProjectBundles().CopyFormatId(format);
    // 둘 다 오르기만 하므로 합도 어느 한쪽이 바뀔 때마다 오른다.
    return provider->LibraryRevision(StringView(format), shader::ShaderLibraryKind::Engine) +
           provider->LibraryRevision(StringView(format), shader::ShaderLibraryKind::Project);
}

bool RenderSceneConnection::IsReady() const noexcept {
    MaterialRenderInfo info;
    if (!started_ || !resources_.FindMaterial(EngineDefaultSurfaceMaterialId, info) ||
        info.state != MaterialRenderState::Ready) {
        return false;
    }

    // 멈추는 연결은 제거만 보낸다 — 그릴 셰이더를 기다리지 않는다.
    if (stopping_) {
        return true;
    }

    const RenderSceneShaderReadiness readiness =
        JudgeMaterialShaderReadiness(shaderHost_, info.desc);
    return readiness == RenderSceneShaderReadiness::NotSource ||
           readiness == RenderSceneShaderReadiness::Ready;
}

MaterialNextVerdict RenderSceneConnection::JudgeNext(void* context, AssetId material,
                                                     const MaterialRenderInfo& next) noexcept {
    auto* connection = static_cast<RenderSceneConnection*>(context);
    const RenderSceneShaderReadiness readiness =
        JudgeMaterialShaderReadiness(connection->shaderHost_, next.desc);
    if (IsRenderSceneShaderFatal(readiness)) {
        Log::Error(LogRenderSceneConnection,
                   "The shaders of the new version of material {Asset} cannot be provided "
                   "({Readiness}); the current version stays",
                   material, RenderSceneShaderReadinessName(readiness));
        return MaterialNextVerdict::Drop;
    }

    if (readiness == RenderSceneShaderReadiness::Waiting) {
        connection->nextWaitsForShaders_ = true;
        return MaterialNextVerdict::Wait;
    }

    // 컬렉션의 배치만 바뀌고 머티리얼은 아직 다시 쿠킹하지 않은 판이다. 그리면 기본 머티리얼이
    // 되므로 버리고 지금 판을 둔다. 캐시는 다음 에셋 바꾸기가 끝나면 다시 요청하므로, 다시 쿠킹한
    // 판을 받는다(Docs/Design/MaterialSystem 9.9절).
    if (next.desc != nullptr && !MaterialCollectionLayoutsMatch(*next.desc)) {
        Log::Warning(LogRenderSceneConnection,
                     "Material {Asset} was cooked for an older layout of a parameter collection; "
                     "the current version stays until the material is cooked again",
                     material);
        return MaterialNextVerdict::Drop;
    }

    return MaterialNextVerdict::Publish;
}

void RenderSceneConnection::PublishRefreshed() noexcept {
    nextWaitsForShaders_ = false;
    // 멈추는 연결은 제거만 보낸다.
    if (stopping_) {
        return;
    }

    resources_.PublishNext(&JudgeNext, this, swap_);
    if (!swap_.retired.IsEmpty()) {
        Retiring entry;
        entry.kind = RetiringKind::Superseded;
        entry.superseded = swap_.retired;
        if (!releases_.TryPushBack(entry)) {
            Log::Fatal(LogRenderSceneConnection,
                       "Render scene could not queue the release of replaced resources");
        }
    }

    // 런타임 머티리얼의 값 사본은 부모와 텍스처의 옛 판을 빌린다. BuildFrame의 Update가 새 판으로
    // 다시 만든다.
    runtimeMaterials_.NoteRefreshed(swap_);
    for (const AssetId asset : swap_.materials) {
        MarkMaterialRefreshed(asset, true);
    }

    for (const AssetId asset : swap_.refilledMaterials) {
        // 텍스처만 바뀌었다. 목록까지 새로 잡으면 이 머티리얼이 쥔 옛 profile 값이 다른 머티리얼이
        // 먼저 보낸 새 값을 덮는다. profile의 텍스처만 옮긴다.
        if (MarkMaterialRefreshed(asset, false)) {
            RefreshProfileTextures(asset);
        }
    }

    for (const AssetId asset : swap_.sparseVolumeTextures) {
        RenewSparseVolumeTextureId(asset);
    }

    if (!swap_.textures.IsEmpty()) {
        lightmapAtlases_.ForEach(
            [this](const RenderLightmapAtlasKey& atlas, Shared& shared) noexcept {
                for (const AssetId texture : swap_.textures) {
                    if (texture == atlas.coefficients || texture == atlas.skyOcclusion ||
                        texture == atlas.staticShadow) {
                        // 아직 추가되지 않은 atlas는 추가가 새 텍스처를 싣는다.
                        shared.replaceNeeded = shared.added;
                    }
                }
            });
    }

    if (swap_.textures.IsEmpty() && swap_.materials.IsEmpty() &&
        swap_.refilledMaterials.IsEmpty()) {
        return;
    }

    for (RenderSceneSubsystem* world : worlds_) {
        world->NoteResourcesRefreshed(swap_);
    }
}

bool RenderSceneConnection::MarkMaterialRefreshed(AssetId asset, bool listsStale) noexcept {
    bool used = false;
    const auto mark = [&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        used = true;
        // 아직 추가되지 않은 머티리얼은 추가가 새 내용을 싣는다. 다만 목록은 이미 잡았을 수
        // 있다(거부된 packet, SVT 대기).
        shared.replaceNeeded = shared.added;
        if (listsStale) {
            shared.profilesStale = materialProfiles_.Find(ref) != nullptr;
            shared.sparseVolumesStale = materialSparseVolumes_.Find(ref) != nullptr;
        }
    };
    if (Shared* shared = materials_.Find(SceneMaterialRef(asset))) {
        mark(SceneMaterialRef(asset), *shared);
    }

    if (runtimeMaterials_.Count() == 0) {
        return used;
    }

    materials_.ForEach([&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        if (ref.IsRuntime() && runtimeMaterials_.ParentOf(ref.runtime) == asset) {
            mark(ref, shared);
        }
    });
    return used;
}

void RenderSceneConnection::RenewSparseVolumeTextureId(AssetId svt) noexcept {
    Shared* shared = sparseVolumeTextures_.Find(svt);
    if (shared == nullptr) {
        return;
    }

    // SVT가 실패한 동안 빈 칸으로 보낸 머티리얼도 있을 수 있으므로 쓰는 머티리얼은 늘 다시 싣는다.
    materialSparseVolumes_.ForEach(
        [this, svt](const SceneMaterialRef& material, const Array<AssetId>& slots) noexcept {
            Shared* user = materials_.Find(material);
            for (const AssetId used : slots) {
                if (used == svt && user != nullptr) {
                    user->replaceNeeded = user->added;
                }
            }
        });
    if (!shared->added) {
        // 렌더러에 간 적이 없으면 지금 id로 새 내용을 추가한다.
        return;
    }

    auto slot = Allocate(sparseVolumeTextureSlots_);
    if (!slot) {
        // 옛 판의 자원은 곧 놓인다 — 렌더러에서 옛 id를 지우지 못하면 계약을 지킬 수 없다.
        Log::Fatal(LogRenderSceneConnection,
                   "The new version of a sparse volume texture could not take a render id");
        return;
    }

    Retiring old;
    old.asset = svt;
    old.kind = RetiringKind::SparseVolumeTextureId;
    old.slot = shared->slot;
    old.removeNeeded = true;
    if (!releases_.TryPushBack(old)) {
        Log::Fatal(LogRenderSceneConnection,
                   "Render scene could not queue a sparse volume texture removal");
    }

    shared->slot = slot.Value();
    shared->added = false;
}

bool RenderSceneConnection::HasPendingReplaces() const noexcept {
    bool pending = false;
    materials_.ForEach([&pending](const SceneMaterialRef&, const Shared& shared) noexcept {
        pending = pending || (shared.replaceNeeded && !shared.replaceInFlight);
    });
    return pending;
}

bool RenderSceneConnection::HasPendingAtlasReplaces() const noexcept {
    bool pending = false;
    lightmapAtlases_.ForEach(
        [&pending](const RenderLightmapAtlasKey&, const Shared& shared) noexcept {
            pending = pending || (shared.replaceNeeded && !shared.replaceInFlight);
        });
    return pending;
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
                      "Render scenes wait {Frames} frames for the engine default material {Asset} "
                      "(shaders {Readiness})",
                      static_cast<uint64>(notReadyFrames_), EngineDefaultSurfaceMaterialId,
                      RenderSceneShaderReadinessName(ShaderReadiness()));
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
    // 컴포넌트가 쥔 에셋도 다시 저장됐으면 새 판을 요청한다(통지는 뒤의 Pump — 여기서 월드가 바뀌지
    // 않는다). 구운 조명 자료도 같다. 다른 World가 읽어 둔 새 판이면 여기서 바로 바뀌고 아래
    // Prepare가 본다.
    for (RenderSceneSubsystem* world : worlds_) {
        World* host = world->GetWorldOrNull();
        if (auto* loader = host != nullptr ? host->GetSubsystem<ComponentAssetLoader>() : nullptr) {
            loader->RequestChangedAssets();
        }

        if (auto* lighting =
                host != nullptr ? host->GetSubsystem<LevelLightingRegistry>() : nullptr) {
            lighting->RequestChangedData();
        }

        if (auto* collections =
                host != nullptr ? host->GetSubsystem<ParameterCollectionSubsystem>() : nullptr) {
            collections->RequestChangedCollections();
        }
    }

    // 다시 저장한 에셋의 새 판으로 바꾼다. 이 뒤로 packet이 끝날 때까지 자원 값은 바뀌지 않는다.
    ReleaseFullTextures(false);
    PublishRefreshed();
    // 런타임 머티리얼의 새 값과 준비를 반영한다(아래에서 이번 프레임에 실을 값이 정해진다).
    runtimeMaterials_.Update();
    if (runtimeMaterials_.HasTextureChanges()) {
        for (RenderSceneSubsystem* world : worlds_) {
            world->NoteRuntimeTexturesChanged(runtimeMaterials_);
        }
    }

    // 모든 월드의 대기 프리미티브를 먼저 본다 — 같은 프레임에 준비된 인스턴스의 메시·머티리얼이
    // 이번 전역 추가에 들어가야 한다(리뷰 반영).
    for (RenderSceneSubsystem* world : worlds_) {
        if (auto prepared = world->Prepare(); !prepared) {
            return prepared;
        }
    }

    // 모든 월드가 적은 뒤에 잊는다. 앞에서 실패하면 다음 프레임에 다시 알린다.
    runtimeMaterials_.ClearTextureChanges();
    // 이번 프레임에도 쓰지 않는 기록을 지운다. render state를 다시 만든 컴포넌트는 위에서 다시
    // 잡았으므로 버퍼를 다시 올리지 않는다.
    RetireUnusedSceneMeshes();
    NoteSettledTextures();

    // 전역 추가(준비된 것만 — 인스턴스는 준비된 메시·머티리얼만 쓴다)와 제거다.
    usize meshAdds = 0;
    usize materialAdds = 0;
    usize materialReplaces = 0;
    meshes_.ForEach([&](const RenderMeshKey& key, Shared& shared) noexcept {
        MeshRenderInfo info;
        shared.addInFlight =
            !shared.added && resources_.FindMesh(key, info) && info.desc != nullptr;
        meshAdds += shared.addInFlight ? 1u : 0u;
    });
    const usize sceneMeshAdds = PrepareSceneMeshes();
    // 준비된 머티리얼의 SVT 사용자를 먼저 잡는다 — 이미 준비된 SVT는 아래 SVT 추가에 바로 든다.
    materials_.ForEach([&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        MaterialRenderInfo info;
        // 새 판으로 다시 만들지 못한 런타임 사본은 싣지 않는다(다음 프레임에 다시 만든다).
        const bool ready = (!shared.added || shared.replaceNeeded) && FindMaterial(ref, info) &&
                           info.desc != nullptr &&
                           !(ref.IsRuntime() && runtimeMaterials_.IsRebuildPending(ref.runtime));
        shared.addInFlight = ready && !shared.added;
        shared.replaceInFlight = ready && shared.added;
        const bool listed = materialSparseVolumes_.Find(ref) != nullptr;
        if (!ready ||
            (listed ? !shared.sparseVolumesStale : info.sparseVolumeTextureAssets.IsEmpty())) {
            return;
        }

        if (auto used = UseMaterialSparseVolumes(ref, info); !used) {
            if (!shared.sparseVolumeFailureReported) {
                shared.sparseVolumeFailureReported = true;
                Log::Error(LogRenderSceneConnection,
                           "Render material {Asset} could not record its sparse volume textures "
                           "({Error}); sending it is retried every frame",
                           LoggedAssetOf(ref), ErrorCodeName(used.Error()));
            }

            shared.addInFlight = false;
            shared.replaceInFlight = false;
            return;
        }

        shared.sparseVolumeFailureReported = false;
        shared.sparseVolumesStale = false;
    });
    usize atlasAdds = 0;
    usize atlasReplaces = 0;
    lightmapAtlases_.ForEach([&](const RenderLightmapAtlasKey& atlas, Shared& shared) noexcept {
        const bool needed = !shared.added || shared.replaceNeeded;
        const RenderLightmapAtlasState state =
            needed ? LightmapAtlasState(atlas) : RenderLightmapAtlasState::Unknown;
        const bool ready = state == RenderLightmapAtlasState::Ready;
        shared.addInFlight = ready && !shared.added;
        shared.replaceInFlight = ready && shared.added;
        // 새 판을 그릴 수 없으면 옛 텍스처로 계속 그린다. 고쳐 저장할 때까지 옛 판을 쥔다.
        const bool failed = shared.replaceNeeded && state == RenderLightmapAtlasState::Failed;
        if (failed && !shared.replaceFailureReported) {
            Log::Warning(LogRenderSceneConnection,
                         "Lightmap texture {Asset} was saved again but a texture of its atlas "
                         "cannot be drawn; the previous version stays until it is fixed",
                         atlas.coefficients);
        }

        shared.replaceFailureReported = failed;
        atlasAdds += shared.addInFlight ? 1u : 0u;
        atlasReplaces += shared.replaceInFlight ? 1u : 0u;
    });
    for (LaneLightmapAtlas& atlas : laneAtlases_) {
        atlas.addInFlight = !atlas.added;
        atlasAdds += atlas.addInFlight ? 1u : 0u;
    }

    usize svtAdds = 0;
    sparseVolumeTextures_.ForEach([&](const AssetId& asset, Shared& shared) noexcept {
        SparseVolumeTextureRenderInfo info;
        shared.addInFlight = !shared.added && resources_.FindSparseVolumeTexture(asset, info) &&
                             info.desc != nullptr;
        svtAdds += shared.addInFlight ? 1u : 0u;
    });
    materials_.ForEach([&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        MaterialRenderInfo info;
        // SVT가 정해질 때까지 추가·교체하지 않는다(6.14절 8항 — 렌더러는 그때의 id를 쓴다). 교체를
        // 기다리는 동안 렌더러는 옛 판을 그린다.
        const bool settled = (shared.addInFlight || shared.replaceInFlight) &&
                             MaterialSparseVolumesSettled(ref) && FindMaterial(ref, info);
        shared.addInFlight = shared.addInFlight && settled;
        shared.replaceInFlight = shared.replaceInFlight && settled;
        const bool listed = materialProfiles_.Find(ref) != nullptr;
        const bool needsProfiles = listed ? shared.profilesStale
                                          : !info.subsurfaceProfileAssets.IsEmpty() ||
                                                !info.subsurfaceProfileOverride.IsNull() ||
                                                !info.toonProfileAssets.IsEmpty() ||
                                                !info.toonProfileOverride.IsNull() ||
                                                !info.specularProfileAssets.IsEmpty() ||
                                                !info.specularProfileOverride.IsNull();
        // 첫 추가를 실을 때 profile 사용자를 잡는다(받아들여지지 않아도 유지 — 다음 packet에 다시
        // 싣고, 놓기는 머티리얼 Unuse). 실패하면 이번 프레임에는 이 머티리얼을 싣지 않는다.
        if (settled && needsProfiles) {
            if (auto used = UseProfiles(ref, info); !used) {
                // 실패가 이어지면(id 한도 등) 매 프레임 다시 시도하므로 머티리얼마다 한 번 알린다.
                if (!shared.profileFailureReported) {
                    shared.profileFailureReported = true;
                    Log::Error(LogRenderSceneConnection,
                               "Render material {Asset} could not take its profiles "
                               "({Error}); sending it is retried every frame",
                               LoggedAssetOf(ref), ErrorCodeName(used.Error()));
                }

                shared.addInFlight = false;
                shared.replaceInFlight = false;
            } else {
                shared.profileFailureReported = false;
                shared.profilesStale = false;
            }
        }

        materialAdds += shared.addInFlight ? 1u : 0u;
        materialReplaces += shared.replaceInFlight ? 1u : 0u;
    });
    const auto countProfiles = [](auto& table, usize& adds, usize& updates) noexcept {
        table.ForEach([&](const AssetId&, auto& entry) noexcept {
            entry.shared.addInFlight = !entry.shared.added;
            entry.updateInFlight = entry.shared.added && entry.updateNeeded;
            adds += entry.shared.addInFlight ? 1u : 0u;
            updates += entry.updateInFlight ? 1u : 0u;
        });
    };
    usize profileAdds = 0;
    usize profileUpdates = 0;
    countProfiles(subsurfaceProfiles_, profileAdds, profileUpdates);
    usize toonAdds = 0;
    usize toonUpdates = 0;
    countProfiles(toonProfiles_, toonAdds, toonUpdates);
    usize specularAdds = 0;
    usize specularUpdates = 0;
    countProfiles(specularProfiles_, specularAdds, specularUpdates);
    usize meshRemoves = 0;
    usize materialRemoves = 0;
    usize profileRemoves = 0;
    usize toonRemoves = 0;
    usize specularRemoves = 0;
    usize svtRemoves = 0;
    usize atlasRemoves = 0;
    // 교체를 기다리는 머티리얼이 렌더러에 있으면 그 옛 판이 profile·SVT를 아직 쓴다 — 제거를 미룬다
    // (먼저 보내면 렌더러가 Busy로 거부한다).
    const bool replacesPending = HasPendingReplaces();
    for (Retiring& entry : releases_) {
        const bool usedByMaterials = entry.kind == RetiringKind::SubsurfaceProfile ||
                                     entry.kind == RetiringKind::ToonProfile ||
                                     entry.kind == RetiringKind::SpecularProfile ||
                                     entry.kind == RetiringKind::SparseVolumeTexture ||
                                     entry.kind == RetiringKind::SparseVolumeTextureId;
        entry.removeInFlight =
            entry.removeNeeded && !entry.markerSet && !(replacesPending && usedByMaterials);
        meshRemoves += entry.removeInFlight && (entry.kind == RetiringKind::Mesh ||
                                                entry.kind == RetiringKind::SceneMesh)
                           ? 1u
                           : 0u;
        materialRemoves += entry.removeInFlight && entry.kind == RetiringKind::Material ? 1u : 0u;
        profileRemoves +=
            entry.removeInFlight && entry.kind == RetiringKind::SubsurfaceProfile ? 1u : 0u;
        toonRemoves += entry.removeInFlight && entry.kind == RetiringKind::ToonProfile ? 1u : 0u;
        specularRemoves +=
            entry.removeInFlight && entry.kind == RetiringKind::SpecularProfile ? 1u : 0u;
        svtRemoves += entry.removeInFlight && (entry.kind == RetiringKind::SparseVolumeTexture ||
                                               entry.kind == RetiringKind::SparseVolumeTextureId)
                          ? 1u
                          : 0u;
        atlasRemoves += entry.removeInFlight && (entry.kind == RetiringKind::LightmapAtlas ||
                                                 entry.kind == RetiringKind::LaneLightmapAtlas)
                            ? 1u
                            : 0u;
    }

    // 월드가 없어도 전역 제거가 있으면 관리용 장면(index 0 — 월드 장면은 1부터) packet 하나에
    // 싣는다 (Retiring 자원이 월드가 생길 때까지 남지 않게). profile 제거만 있어도 그렇다(마지막
    // 사용자 머티리얼이 보낸 적 없이 놓이면 profile 제거가 혼자 남는다). 새 판으로 바꾼 머티리얼과
    // toon·specular profile도 그렇다 — 이때는 교체가 가리키는 추가까지 함께 싣는다.
    const bool replacing = (materialReplaces + toonUpdates + specularUpdates + atlasReplaces) != 0;
    const bool housekeeping =
        worlds_.IsEmpty() &&
        (replacing || (meshRemoves + materialRemoves + profileRemoves + toonRemoves +
                       specularRemoves + svtRemoves + atlasRemoves) != 0);
    if (worlds_.IsEmpty() && !housekeeping) {
        // 추가를 실은 packet이 없다 — 추가 마커를 지운다(Commit(true)가 added로 만들지 않게).
        ClearInFlight();
        buildOpen_ = true;
        return Result<void>::Success();
    }

    const usize packetCount = housekeeping ? 1 : worlds_.Size();
    auto packets = arena.TryNewArray<render::RendererFramePacket>(packetCount);
    auto meshAddArray = arena.TryNewArray<render::RenderMeshAdd>(meshAdds + sceneMeshAdds);
    auto materialAddArray = arena.TryNewArray<render::RenderMaterialAdd>(materialAdds);
    auto materialReplaceArray = arena.TryNewArray<render::RenderMaterialAdd>(materialReplaces);
    auto meshRemoveArray = arena.TryNewArray<render::RenderMeshId>(meshRemoves);
    auto materialRemoveArray = arena.TryNewArray<render::RenderMaterialId>(materialRemoves);
    auto profileAddArray = arena.TryNewArray<render::RenderSubsurfaceProfileAdd>(profileAdds);
    auto profileUpdateArray =
        arena.TryNewArray<render::RenderSubsurfaceProfileUpdate>(profileUpdates);
    auto profileSettingsArray =
        arena.TryNewArray<material::SubsurfaceProfileSettings>(profileAdds + profileUpdates);
    auto profileRemoveArray = arena.TryNewArray<render::RenderSubsurfaceProfileId>(profileRemoves);
    auto toonAddArray = arena.TryNewArray<render::RenderToonProfileAdd>(toonAdds);
    auto toonUpdateArray = arena.TryNewArray<render::RenderToonProfileUpdate>(toonUpdates);
    auto toonRampArray = arena.TryNewArray<render::RenderToonRampSample>(
        (toonAdds + toonUpdates) * render::RenderToonRampSamples);
    auto toonRemoveArray = arena.TryNewArray<render::RenderToonProfileId>(toonRemoves);
    auto specularAddArray = arena.TryNewArray<render::RenderSpecularProfileAdd>(specularAdds);
    auto specularUpdateArray =
        arena.TryNewArray<render::RenderSpecularProfileUpdate>(specularUpdates);
    auto specularCurveArray = arena.TryNewArray<render::RenderSpecularProfileSample>(
        (specularAdds + specularUpdates) * render::RenderSpecularProfileSamples);
    auto specularRemoveArray = arena.TryNewArray<render::RenderSpecularProfileId>(specularRemoves);
    auto svtAddArray = arena.TryNewArray<render::RenderSparseVolumeTextureAdd>(svtAdds);
    auto svtRemoveArray = arena.TryNewArray<render::RenderSparseVolumeTextureId>(svtRemoves);
    auto atlasAddArray = arena.TryNewArray<render::RenderLightmapAtlasAdd>(atlasAdds);
    auto atlasReplaceArray = arena.TryNewArray<render::RenderLightmapAtlasAdd>(atlasReplaces);
    auto atlasRemoveArray = arena.TryNewArray<render::RenderLightmapAtlasId>(atlasRemoves);
    if (!packets || !meshAddArray || !materialAddArray || !meshRemoveArray ||
        !materialRemoveArray || !profileAddArray || !profileSettingsArray || !profileRemoveArray ||
        !toonAddArray || !toonUpdateArray || !toonRampArray || !toonRemoveArray || !svtAddArray ||
        !svtRemoveArray || !materialReplaceArray || !profileUpdateArray || !specularAddArray ||
        !specularUpdateArray || !specularCurveArray || !specularRemoveArray || !atlasAddArray ||
        !atlasReplaceArray || !atlasRemoveArray) {
        ClearInFlight();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize mesh = 0;
    meshes_.ForEach([&](const RenderMeshKey& key, Shared& shared) noexcept {
        MeshRenderInfo info;
        if (shared.addInFlight && resources_.FindMesh(key, info)) {
            meshAddArray.Value()[mesh++] =
                render::RenderMeshAdd{render::RenderMeshId{shared.slot}, *info.desc};
        }
    });
    FillSceneMeshes(
        Span<render::RenderMeshAdd>(meshAddArray.Value().Data() + meshAdds, sceneMeshAdds));
    usize material = 0;
    usize replace = 0;
    Result<void> filled = Result<void>::Success();
    materials_.ForEach([&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        MaterialRenderInfo info;
        if ((shared.addInFlight || shared.replaceInFlight) && FindMaterial(ref, info)) {
            render::RenderMaterialAdd& add = shared.addInFlight
                                                 ? materialAddArray.Value()[material++]
                                                 : materialReplaceArray.Value()[replace++];
            add = render::RenderMaterialAdd{render::RenderMaterialId{shared.slot}, *info.desc};
            CarryTextureContent(info, shared, add.desc);
            if (filled) {
                filled = CopyTextures(arena, add.desc);
            }

            if (filled) {
                filled = FillProfileIds(arena, ref, add.desc);
            }

            if (filled) {
                filled = FillSparseVolumeIds(arena, ref, add.desc);
            }

            if (filled) {
                filled = KeepMaterialIds(ref, add.desc);
            }
        }
    });
    if (!filled) {
        ClearInFlight();
        return filled;
    }

    Span<const render::RenderMaterialUpdate> materialUpdates;
    if (!housekeeping) {
        auto updates = BuildMaterialUpdates(arena);
        if (!updates) {
            ClearInFlight();
            return Result<void>::Failure(updates.Error());
        }

        materialUpdates = updates.Value();
    }

    usize atlas = 0;
    usize atlasReplace = 0;
    lightmapAtlases_.ForEach([&](const RenderLightmapAtlasKey& key, Shared& shared) noexcept {
        if (shared.addInFlight || shared.replaceInFlight) {
            render::RenderLightmapAtlasAdd& add = shared.addInFlight
                                                      ? atlasAddArray.Value()[atlas++]
                                                      : atlasReplaceArray.Value()[atlasReplace++];
            add = render::RenderLightmapAtlasAdd{render::RenderLightmapAtlasId{shared.slot},
                                                 MakeLightmapAtlasDesc(key)};
        }
    });
    for (const LaneLightmapAtlas& entry : laneAtlases_) {
        if (entry.addInFlight) {
            atlasAddArray.Value()[atlas++] = render::RenderLightmapAtlasAdd{
                render::RenderLightmapAtlasId{entry.slot}, entry.desc};
        }
    }

    usize svt = 0;
    sparseVolumeTextures_.ForEach([&](const AssetId& asset, Shared& shared) noexcept {
        SparseVolumeTextureRenderInfo info;
        if (shared.addInFlight && resources_.FindSparseVolumeTexture(asset, info)) {
            svtAddArray.Value()[svt++] = render::RenderSparseVolumeTextureAdd{
                render::RenderSparseVolumeTextureId{shared.slot}, *info.desc};
        }
    });
    usize profile = 0;
    usize profileUpdate = 0;
    subsurfaceProfiles_.ForEach([&](const AssetId&, const auto& entry) noexcept {
        if (entry.updateInFlight) {
            // 값 자리는 추가 다음이다.
            material::SubsurfaceProfileSettings& settings =
                profileSettingsArray.Value()[profileAdds + profileUpdate];
            settings = entry.value;
            render::RenderSubsurfaceProfileUpdate& update =
                profileUpdateArray.Value()[profileUpdate++];
            update.id = render::RenderSubsurfaceProfileId{entry.shared.slot};
            update.desc.settings = &settings;
        }

        if (entry.shared.addInFlight) {
            profileSettingsArray.Value()[profile] = entry.value;
            render::RenderSubsurfaceProfileAdd& add = profileAddArray.Value()[profile];
            add.id = render::RenderSubsurfaceProfileId{entry.shared.slot};
            add.desc.settings = &profileSettingsArray.Value()[profile];
            ++profile;
        }
    });
    usize toonAdd = 0;
    usize toonUpdate = 0;
    toonProfiles_.ForEach([&](const AssetId&, const auto& entry) noexcept {
        if (!entry.shared.addInFlight && !entry.updateInFlight) {
            return;
        }

        // 렌더 lane이 읽기 전에 이 profile의 사용자가 없어질 수 있어 샘플도 복사한다.
        render::RenderToonRampSample* ramp =
            toonRampArray.Value().Data() + (toonAdd + toonUpdate) * render::RenderToonRampSamples;
        const ToonProfileRenderData& data = *entry.value;
        for (uint32 sample = 0; sample < render::RenderToonRampSamples; ++sample) {
            ramp[sample] = data.ramp[sample];
        }

        const render::RenderToonProfileId id{entry.shared.slot};
        render::RenderToonProfileDesc desc = data.Desc();
        desc.ramp = Span<const render::RenderToonRampSample>(ramp, render::RenderToonRampSamples);
        if (entry.shared.addInFlight) {
            toonAddArray.Value()[toonAdd++] = render::RenderToonProfileAdd{id, desc};
        } else {
            toonUpdateArray.Value()[toonUpdate++] = render::RenderToonProfileUpdate{id, desc};
        }
    });
    usize specularAdd = 0;
    usize specularUpdate = 0;
    specularProfiles_.ForEach([&](const AssetId&, const auto& entry) noexcept {
        if (!entry.shared.addInFlight && !entry.updateInFlight) {
            return;
        }

        constexpr uint32 Samples = render::RenderSpecularProfileSamples;
        render::RenderSpecularProfileSample* curves =
            specularCurveArray.Value().Data() + (specularAdd + specularUpdate) * Samples;
        const SpecularProfileRenderData& data = *entry.value;
        for (uint32 sample = 0; sample < Samples; ++sample) {
            curves[sample] = data.curves[sample];
        }

        const render::RenderSpecularProfileId id{entry.shared.slot};
        render::RenderSpecularProfileDesc desc = data.Desc();
        desc.curves = Span<const render::RenderSpecularProfileSample>(curves, Samples);
        if (entry.shared.addInFlight) {
            specularAddArray.Value()[specularAdd++] = render::RenderSpecularProfileAdd{id, desc};
        } else {
            specularUpdateArray.Value()[specularUpdate++] =
                render::RenderSpecularProfileUpdate{id, desc};
        }
    });
    usize meshRemove = 0;
    usize materialRemove = 0;
    usize profileRemove = 0;
    usize toonRemove = 0;
    usize specularRemove = 0;
    usize svtRemove = 0;
    usize atlasRemove = 0;
    for (const Retiring& entry : releases_) {
        if (!entry.removeInFlight) {
            continue;
        }

        switch (entry.kind) {
        case RetiringKind::Mesh:
        case RetiringKind::SceneMesh:
            meshRemoveArray.Value()[meshRemove++] = render::RenderMeshId{entry.slot};
            break;
        case RetiringKind::Material:
            materialRemoveArray.Value()[materialRemove++] = render::RenderMaterialId{entry.slot};
            break;
        case RetiringKind::SubsurfaceProfile:
            profileRemoveArray.Value()[profileRemove++] =
                render::RenderSubsurfaceProfileId{entry.slot};
            break;
        case RetiringKind::ToonProfile:
            toonRemoveArray.Value()[toonRemove++] = render::RenderToonProfileId{entry.slot};
            break;
        case RetiringKind::SpecularProfile:
            specularRemoveArray.Value()[specularRemove++] =
                render::RenderSpecularProfileId{entry.slot};
            break;
        case RetiringKind::SparseVolumeTexture:
        case RetiringKind::SparseVolumeTextureId:
            svtRemoveArray.Value()[svtRemove++] = render::RenderSparseVolumeTextureId{entry.slot};
            break;
        case RetiringKind::LightmapAtlas:
        case RetiringKind::LaneLightmapAtlas:
            atlasRemoveArray.Value()[atlasRemove++] = render::RenderLightmapAtlasId{entry.slot};
            break;
        case RetiringKind::Texture:
        case RetiringKind::Superseded:
            break;
        }
    }

    const Span<const render::RenderSubsurfaceProfileId> profileRemoveSpan(
        profileRemoveArray.Value().Data(), profileRemoves);
    const Span<const render::RenderToonProfileId> toonRemoveSpan(toonRemoveArray.Value().Data(),
                                                                 toonRemoves);
    const Span<const render::RenderSpecularProfileId> specularRemoveSpan(
        specularRemoveArray.Value().Data(), specularRemoves);
    const Span<const render::RenderSparseVolumeTextureId> svtRemoveSpan(
        svtRemoveArray.Value().Data(), svtRemoves);
    const Span<const render::RenderLightmapAtlasId> atlasRemoveSpan(atlasRemoveArray.Value().Data(),
                                                                    atlasRemoves);

    const auto carryAdds = [&](render::SceneChangeList& changes) noexcept {
        changes.subsurfaceProfileAdds = Span<const render::RenderSubsurfaceProfileAdd>(
            profileAddArray.Value().Data(), profileAdds);
        changes.subsurfaceProfileUpdates = Span<const render::RenderSubsurfaceProfileUpdate>(
            profileUpdateArray.Value().Data(), profileUpdates);
        changes.toonProfileAdds =
            Span<const render::RenderToonProfileAdd>(toonAddArray.Value().Data(), toonAdds);
        changes.toonProfileUpdates = Span<const render::RenderToonProfileUpdate>(
            toonUpdateArray.Value().Data(), toonUpdates);
        changes.specularProfileAdds = Span<const render::RenderSpecularProfileAdd>(
            specularAddArray.Value().Data(), specularAdds);
        changes.specularProfileUpdates = Span<const render::RenderSpecularProfileUpdate>(
            specularUpdateArray.Value().Data(), specularUpdates);
        changes.materialAdds =
            Span<const render::RenderMaterialAdd>(materialAddArray.Value().Data(), materialAdds);
        changes.materialReplaces = Span<const render::RenderMaterialAdd>(
            materialReplaceArray.Value().Data(), materialReplaces);
        changes.materialUpdates = materialUpdates;
        changes.meshAdds = Span<const render::RenderMeshAdd>(meshAddArray.Value().Data(),
                                                             meshAdds + sceneMeshAdds);
        changes.lightmapAtlasAdds =
            Span<const render::RenderLightmapAtlasAdd>(atlasAddArray.Value().Data(), atlasAdds);
        changes.lightmapAtlasReplaces = Span<const render::RenderLightmapAtlasAdd>(
            atlasReplaceArray.Value().Data(), atlasReplaces);
        changes.sparseVolumeTextureAdds =
            Span<const render::RenderSparseVolumeTextureAdd>(svtAddArray.Value().Data(), svtAdds);
    };
    if (housekeeping) {
        render::RendererFramePacket& packet = packets.Value()[0];
        packet.scene = render::RenderSceneId{};
        if (replacing) {
            carryAdds(packet.changes);
            NoteStreamedAddsSent();
        } else {
            // 제거만 보내는 관리용 packet은 추가를 싣지 않는다.
            ClearInFlight();
        }

        // Stop 뒤 packet은 기본 머티리얼 제거를 싣는다 — 렌더러가 붙잡은 것을 먼저 놓게 한다.
        packet.changes.releaseEngineDefaultMaterial = stopping_;
        packet.changes.meshRemoves =
            Span<const render::RenderMeshId>(meshRemoveArray.Value().Data(), meshRemoves);
        packet.changes.materialRemoves = Span<const render::RenderMaterialId>(
            materialRemoveArray.Value().Data(), materialRemoves);
        packet.changes.subsurfaceProfileRemoves = profileRemoveSpan;
        packet.changes.toonProfileRemoves = toonRemoveSpan;
        packet.changes.specularProfileRemoves = specularRemoveSpan;
        packet.changes.sparseVolumeTextureRemoves = svtRemoveSpan;
        packet.changes.lightmapAtlasRemoves = atlasRemoveSpan;
        out.packets = Span<const render::RendererFramePacket>(packets.Value().Data(), 1);
        buildOpen_ = true;
        return Result<void>::Success();
    }

    const Shared* engineDefault = materials_.Find(EngineDefaultSurfaceMaterialId);
    for (usize index = 0; index < worlds_.Size(); ++index) {
        RenderSceneSubsystem& world = *worlds_[index];
        render::RendererFramePacket& packet = packets.Value()[index];
        if (auto built = world.BuildChanges(arena, packet.changes); !built) {
            ClearInFlight();
            return built;
        }

        packet.scene = world.SceneId();
        if (auto built = world.RenderTargets().Drawing().Build(arena, packet); !built) {
            ClearInFlight();
            return built;
        }

        if (WorldReports* reports = FindReports(world); reports != nullptr) {
            packet.polyteReport = &reports->polyte;
            packet.idleMovableReport = &reports->idleMovables;
        }

        if (auto built = world.BuildTerrainGrassMaps(arena, packet); !built) {
            ClearInFlight();
            return built;
        }

        if (auto built = world.BuildSurfaceMaterialTraces(arena, packet); !built) {
            ClearInFlight();
            return built;
        }

        if (index == 0) {
            carryAdds(packet.changes);
        }

        if (index + 1 == worlds_.Size()) {
            packet.changes.meshRemoves =
                Span<const render::RenderMeshId>(meshRemoveArray.Value().Data(), meshRemoves);
            packet.changes.materialRemoves = Span<const render::RenderMaterialId>(
                materialRemoveArray.Value().Data(), materialRemoves);
            packet.changes.subsurfaceProfileRemoves = profileRemoveSpan;
            packet.changes.toonProfileRemoves = toonRemoveSpan;
            packet.changes.specularProfileRemoves = specularRemoveSpan;
            packet.changes.sparseVolumeTextureRemoves = svtRemoveSpan;
            packet.changes.lightmapAtlasRemoves = atlasRemoveSpan;
        }

        // 각 월드의 첫 packet에 엔진 기본 머티리얼을 싣는다(렌더러 전역 — 같은 id 반복은 무동작).
        if (!world.EngineDefaultSent() && engineDefault != nullptr) {
            packet.changes.engineDefaultMaterial = render::RenderMaterialId{engineDefault->slot};
            world.SetEngineDefaultInFlight(true);
        }

        World* host = world.GetWorldOrNull();
        if (views != nullptr && host != nullptr) {
            // 공급 함수는 카메라 칸만 채우고, 시간을 고정하려는 시험만 덮어쓴다. 칸마다 같은 시간을
            // 먼저 채운다(41.6b절 RS14b — World당 view 목록).
            auto slots = arena.TryNewArray<render::ViewDesc>(RenderSceneMaxViewsPerWorld);
            if (!slots) {
                ClearInFlight();
                return Result<void>::Failure(slots.Error());
            }

            const SceneFrameTime frameTime = MakeSceneFrameTime(*host);
            // 지형 view 강제 LOD(Renderer 45.2.9절 — UE GetViewLodOverride가 r.ForceLOD를 읽는다)는
            // render.force_lod다. UE처럼 음수는 모두 끔(−1)이다.
            const int32 forcedLod = render_lod_settings::ForcedLod();

            for (render::ViewDesc& slot : slots.Value()) {
                slot.forcedLod = forcedLod;
                slot.time = frameTime.time;
                slot.realTime = frameTime.realTime;
                slot.deltaTime = frameTime.deltaTime;
                slot.realDeltaTime = frameTime.realDeltaTime;
                slot.worldPaused = host->IsFramePaused();
            }

            const uint32 filled =
                views(user, *host,
                      Span<render::ViewDesc>(slots.Value().Data(), RenderSceneMaxViewsPerWorld));
            if (filled > RenderSceneMaxViewsPerWorld) {
                Log::Error(LogRenderSceneConnection,
                           "The view source returned {Count} views for a world; at most {Limit} "
                           "fit",
                           filled, RenderSceneMaxViewsPerWorld);
                ClearInFlight();
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (uint32 index = 0; index < filled; ++index) {
                if (auto copied = CopyPostMaterials(arena, slots.Value()[index]); !copied) {
                    ClearInFlight();
                    return copied;
                }
            }

            packet.views = Span<const render::ViewDesc>(slots.Value().Data(), filled);
            // 카메라 둘레에 만들고 버리는 시스템이 다음 프레임에 본다(엔진 런타임 43.12절 ERD235).
            // 그리지 않은 프레임은 마지막 값을 남긴다.
            if (filled != 0) {
                Vec3d locations[RenderSceneMaxViewsPerWorld];
                for (uint32 index = 0; index < filled; ++index) {
                    locations[index] = packet.views[index].cameraLocation;
                }

                if (auto noted = host->SetViewLocations(Span<const Vec3d>(locations, filled));
                    !noted) {
                    ClearInFlight();
                    return noted;
                }
            }
        }

        // 다음 프레임 스트리밍 요청이 이번 view를 쓴다(Renderer 47.5g절 6). 그림 없이 변경만
        // 보내는 프레임은 앞 값을 둔다. 지우면 텍스처가 내려가고 다음 그림이 흐리다.
        if (views != nullptr) {
            if (auto stored = world.SetStreamingViews(packet.views); !stored) {
                ClearInFlight();
                return stored;
            }
        }

        // 입자 프레임(Renderer 53.13절 FU13, Plume 10.18.3절)은 view를 정한 뒤 공급자가 만든다.
        // 이번 packet의 Particles 행 추가를 묶음이 가리켜도 된다(BuildChanges가 먼저 돌았다).
        if (auto particles = world.BuildParticles(arena, packet.views, packet.particles);
            !particles) {
            ClearInFlight();
            return particles;
        }

        // World 디버그 그리기·시각화 컴포넌트(Renderer 39.5d·39.5e절)는 프레임마다 싣는다(화면 크기
        // 배율은 이 World의 view로).
        if (auto simple = world.BuildSimpleElements(
                arena, packet.views.IsEmpty() ? nullptr : &packet.views[0], packet.simpleElements);
            !simple) {
            ClearInFlight();
            return simple;
        }
    }

    out.packets = Span<const render::RendererFramePacket>(packets.Value().Data(), worlds_.Size());
    NoteStreamedAddsSent();
    buildOpen_ = true;
    return Result<void>::Success();
}

uint64 RenderSceneConnection::SettledTexturesOf(const MaterialRenderInfo& material) const noexcept {
    uint64 latest = 0;
    if (material.hasTexturedShape) {
        for (const AssetId texture : material.textureAssets) {
            TextureRenderInfo info;
            if (!texture.IsNull() &&
                resources_.FindTexture(texture, TextureUserKind::Streamed, info)) {
                latest = math::Max(latest, info.settledRevision);
            }
        }
    }

    return latest;
}

void RenderSceneConnection::NoteSettledTextures() noexcept {
    const uint64 latest = resources_.SettledTextureRevision();
    if (latest == seenSettledTextures_) {
        return;
    }

    seenSettledTextures_ = latest;
    materials_.ForEach([this](const SceneMaterialRef& ref, Shared& shared) noexcept {
        MaterialRenderInfo info;
        // 아직 보내지 않은 머티리얼은 처음부터 지금의 텍스처로 그린다.
        if (!shared.added || !FindMaterial(ref, info)) {
            return;
        }

        if (const uint64 settled = SettledTexturesOf(info); settled > shared.settledTextures) {
            shared.settledTextures = settled;
            ++shared.settledCount;
            shared.settledUpdateNeeded = true;
        }
    });
}

Result<Span<const render::RenderMaterialUpdate>>
RenderSceneConnection::BuildMaterialUpdates(FrameArena& arena) noexcept {
    using Built = Result<Span<const render::RenderMaterialUpdate>>;
    usize count = 0;
    contentEpochInFlight_ = resources_.TextureContentEpoch();
    const bool contentChanged = contentEpochInFlight_ != contentEpochSent_;
    materials_.ForEach([&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        // 교체를 실었으면 그것이 값도 싣는다. 교체가 기다리는 중이면(SVT 준비) 렌더러에 있는 옛
        // 판의 배치로 값만 보낸다. 삽입 텍스처와 렌더 타깃의 주인이 옛 handle을 바로 놓을 수 있다.
        const bool sendable = shared.added && !shared.replaceInFlight;
        shared.updateInFlight =
            sendable && ref.IsRuntime() &&
            (shared.replaceNeeded ? runtimeMaterials_.PrepareHeldValues(ref.runtime) != nullptr
                                  : runtimeMaterials_.HasUnsentValues(ref.runtime));
        // 텍스처의 새 번호만 보내는 것은 급하지 않다. 기다리는 교체가 있으면 그것이 싣고, 다시
        // 만들지 못한 런타임 사본은 만들어진 뒤 값과 함께 실린다.
        const bool readsChanged = contentChanged && shared.readsRenderTarget;
        if (sendable && !shared.replaceNeeded && !shared.updateInFlight &&
            (shared.settledUpdateNeeded || readsChanged) &&
            !(ref.IsRuntime() && runtimeMaterials_.IsRebuildPending(ref.runtime))) {
            MaterialRenderInfo info;
            bool reads = false;
            shared.updateInFlight =
                FindMaterial(ref, info) && info.desc != nullptr &&
                (shared.settledUpdateNeeded || TextureContentOf(info, reads) != shared.contentSent);
        }

        count += shared.updateInFlight ? 1u : 0u;
    });
    auto updates = arena.TryNewArray<render::RenderMaterialUpdate>(count);
    if (!updates) {
        return Built::Failure(updates.Error());
    }

    usize written = 0;
    Result<void> filled = Result<void>::Success();
    materials_.ForEach([&](const SceneMaterialRef& ref, Shared& shared) noexcept {
        MaterialRenderInfo info;
        if (!filled || !shared.updateInFlight) {
            return;
        }

        render::RenderMaterialDesc desc;
        if (shared.replaceNeeded) {
            // 위에서 만든 것이다. 지금 목록은 새 판의 것이라, 렌더러가 받은 id를 싣는다. 그
            // profile·SVT의 제거는 교체를 기다린다. render target의 내용 번호도 교체가 올린다.
            desc = *runtimeMaterials_.HeldValues(ref.runtime);
            desc.textureContentRevision += shared.contentSent + shared.settledCount;
            shared.contentInFlight = shared.contentSent;
            filled = FillSentIds(arena, ref, desc);
        } else if (FindMaterial(ref, info)) {
            desc = *info.desc;
            CarryTextureContent(info, shared, desc);
            // 런타임 사본은 렌더러가 놓을 때까지 바뀌지 않지만 에셋의 표는 제자리에서 바뀐다.
            filled = ref.IsRuntime() ? Result<void>::Success() : CopyTextures(arena, desc);
            // profile·SVT id는 추가 때 잡은 목록 그대로다(추가와 같은 채우기로 수를 맞춘다).
            if (filled) {
                filled = FillProfileIds(arena, ref, desc);
            }

            if (filled) {
                filled = FillSparseVolumeIds(arena, ref, desc);
            }
        }

        render::RenderMaterialUpdate& update = updates.Value()[written++];
        update.id = render::RenderMaterialId{shared.slot};
        update.parameters = desc.parameters;
        update.textures = desc.textures;
        update.textureExtents = desc.textureExtents;
        update.subsurfaceProfiles = desc.subsurfaceProfiles;
        update.subsurfaceProfileOverride = desc.subsurfaceProfileOverride;
        update.toonProfiles = desc.toonProfiles;
        update.toonProfileOverride = desc.toonProfileOverride;
        update.specularProfiles = desc.specularProfiles;
        update.specularProfileOverride = desc.specularProfileOverride;
        update.sparseVolumeTextures = desc.sparseVolumeTextures;
        update.virtualTextures = desc.virtualTextures;
        update.textureContentRevision = desc.textureContentRevision;
        update.lateTextureRevision = desc.lateTextureRevision;
        update.postProcess = desc.postProcess;
        update.userSceneTextureOverrides = desc.userSceneTextureOverrides;
        update.sceneColorTextureName = desc.sceneColorTextureName;
        update.maxWorldPositionOffset = desc.maxWorldPositionOffset;
        update.displacement = desc.displacement;
    });
    if (!filled) {
        return Built::Failure(filled.Error());
    }

    contentEpochCarried_ = true;
    return Built::Success(
        Span<const render::RenderMaterialUpdate>(updates.Value().Data(), written));
}

uint64 RenderSceneConnection::TextureContentOf(const MaterialRenderInfo& info,
                                               bool& readsRenderTarget) const noexcept {
    uint64 newest = 0;
    readsRenderTarget = false;
    const auto note = [&](const RenderTargetRef& texture) noexcept {
        TextureRenderInfo shown;
        // 정수 형식은 빈 텍스처로 보이므로 내용이 바뀌어도 머티리얼은 그대로다.
        if (!texture.IsNull() &&
            resources_.FindTexture(texture, TextureUserKind::Streamed, shown) &&
            shown.isRenderTarget && ReadsAsFloat(shown)) {
            readsRenderTarget = true;
            newest = shown.contentRevision > newest ? shown.contentRevision : newest;
        }
    };
    for (const AssetId texture : info.textureAssets) {
        note(texture);
    }

    for (const RuntimeRenderTargetId target : info.renderTargets) {
        note(target);
    }

    return newest;
}

void RenderSceneConnection::CarryTextureContent(const MaterialRenderInfo& info, Shared& shared,
                                                render::RenderMaterialDesc& desc) const noexcept {
    shared.contentInFlight = TextureContentOf(info, shared.readsRenderTarget);
    shared.settledTextures = math::Max(shared.settledTextures, SettledTexturesOf(info));
    // 삽입 텍스처의 번호와, 큰 mip이 다 올라온 횟수를 더한다. 셋 다 줄지 않으므로 어느 쪽이
    // 바뀌어도 값이 달라진다(텍스처를 바꿔 끼워 줄어드는 때는 텍스처 id가 다르다).
    desc.textureContentRevision += shared.contentInFlight + shared.settledCount;
}

bool RenderSceneConnection::HasPendingAssets() const noexcept {
    for (const RenderSceneSubsystem* world : worlds_) {
        const World* host = world->GetWorldOrNull();
        const auto* loader = host != nullptr ? host->GetSubsystem<ComponentAssetLoader>() : nullptr;
        if (loader != nullptr && loader->HasPendingAssets()) {
            return true;
        }
    }

    return false;
}

render::RenderMaterialId
RenderSceneConnection::MaterialIdOf(const SceneMaterialRef& material) const noexcept {
    const Shared* shared = material.IsNull() ? nullptr : materials_.Find(material);
    return shared != nullptr ? render::RenderMaterialId{shared->slot} : render::RenderMaterialId{};
}

bool RenderSceneConnection::IsMeshSendable(const RenderMeshKey& mesh) const noexcept {
    const Shared* shared = meshes_.Find(mesh);
    return shared != nullptr && (shared->added || shared->addInFlight);
}

bool RenderSceneConnection::ReportEmptyMeshOnce(const RenderMeshKey& mesh) noexcept {
    Shared* shared = meshes_.Find(mesh);
    if (shared == nullptr) {
        return true;
    }

    if (shared->emptyReported) {
        return false;
    }

    shared->emptyReported = true;
    return true;
}

bool RenderSceneConnection::IsMaterialSendable(const SceneMaterialRef& material) const noexcept {
    if (material.IsNull()) {
        return true;
    }

    const Shared* shared = materials_.Find(material);
    return shared != nullptr && (shared->added || shared->addInFlight);
}

void RenderSceneConnection::Commit(bool accepted) noexcept {
    buildOpen_ = false;
    // 이 틱의 packet이 lane에 있다. 이제 읽기를 올려야 그 packet의 그래프가 쓴 내용까지 읽는다.
    // 아래 마커보다 먼저라 옛 판을 읽는 요청도 그 텍스처를 놓기 전에 돈다. 거부된 packet의 쓰기는
    // 다음 packet이 다시 싣는다. 그때까지 읽기도 기다린다(자원의 Update가 한 프레임 뒤에는 올린다).
    if (accepted) {
        resources_.PostTextureReads();
    }

    if (accepted && contentEpochCarried_) {
        contentEpochSent_ = contentEpochInFlight_;
    }

    contentEpochCarried_ = false;
    for (RenderSceneSubsystem* world : worlds_) {
        world->Commit(accepted);
    }

    // 거부된 packet에 실은 메시·SVT 추가는 소스 참조를 되돌린다(렌더러가 받지 않았다).
    meshes_.ForEach([this, accepted](const RenderMeshKey& mesh, Shared& shared) noexcept {
        if (!accepted && shared.addInFlight) {
            resources_.NoteMeshAddUnsent(mesh);
        }

        shared.added = shared.added || (accepted && shared.addInFlight);
        shared.addInFlight = false;
    });
    materials_.ForEach([this, accepted](const SceneMaterialRef& ref, Shared& shared) noexcept {
        // 받아들여진 값 사본은 렌더러가 빌린다. 앞 사본은 아래 마커 뒤 놓는다.
        if (accepted && ref.IsRuntime()) {
            if (shared.addInFlight || shared.replaceInFlight) {
                runtimeMaterials_.MarkSent(ref.runtime);
                if (MaterialIdRecord* record = sentMaterialIds_.Find(ref)) {
                    record->sent = Move(record->next);
                }
            } else if (shared.updateInFlight) {
                runtimeMaterials_.MarkHeldValuesSent(ref.runtime);
            }
        }

        const bool sent = shared.addInFlight || shared.replaceInFlight || shared.updateInFlight;
        shared.settledUpdateNeeded = shared.settledUpdateNeeded && !(accepted && sent);
        if (accepted && (shared.addInFlight || shared.updateInFlight || shared.replaceInFlight)) {
            shared.contentSent = shared.contentInFlight;
        }

        shared.added = shared.added || (accepted && shared.addInFlight);
        shared.addInFlight = false;
        shared.replaceNeeded = shared.replaceNeeded && !(accepted && shared.replaceInFlight);
        shared.replaceInFlight = false;
        shared.updateInFlight = false;
    });
    const auto commitProfile = [accepted](const AssetId&, auto& entry) noexcept {
        entry.shared.added = entry.shared.added || (accepted && entry.shared.addInFlight);
        entry.shared.addInFlight = false;
        entry.updateNeeded = entry.updateNeeded && !(accepted && entry.updateInFlight);
        entry.updateInFlight = false;
    };
    subsurfaceProfiles_.ForEach(commitProfile);
    toonProfiles_.ForEach(commitProfile);
    specularProfiles_.ForEach(commitProfile);
    lightmapAtlases_.ForEach([accepted](const RenderLightmapAtlasKey&, Shared& shared) noexcept {
        shared.added = shared.added || (accepted && shared.addInFlight);
        shared.addInFlight = false;
        shared.replaceNeeded = shared.replaceNeeded && !(accepted && shared.replaceInFlight);
        shared.replaceInFlight = false;
    });
    for (LaneLightmapAtlas& atlas : laneAtlases_) {
        atlas.added = atlas.added || (accepted && atlas.addInFlight);
        atlas.addInFlight = false;
    }

    sparseVolumeTextures_.ForEach([this, accepted](const AssetId& asset, Shared& shared) noexcept {
        if (!accepted && shared.addInFlight) {
            resources_.NoteSparseVolumeTextureAddUnsent(asset);
        }

        shared.added = shared.added || (accepted && shared.addInFlight);
        shared.addInFlight = false;
    });
    CommitSceneMeshes(accepted);
    if (!accepted) {
        for (Retiring& entry : releases_) {
            entry.removeInFlight = false;
        }

        removedScenesInFlight_ = 0;
        return;
    }

    // 제거가 받아들여졌다 — id index를 다시 쓰고, 자원은 lane 마커가 도달한 뒤 놓는다. 마커가 없는
    // 텍스처도 이 packet 뒤 마커를 단다(그 handle을 실은 desc는 이 packet까지 바뀌었다). 빈
    // BuildFrame(기본 머티리얼 Ready 전) 뒤의 Commit(true)도 여기 오지만, 그때는 아직 장면 packet을
    // 보낸 적이 없어 렌더러가 쥔 텍스처 handle이 없다(Ready는 되돌아가지 않는다 — Failed는 Fatal).
    // 옛 판 묶음은 렌더러가 옛 판을 더 쓰지 않을 때 놓는다: 교체를 기다리는 머티리얼·라이트맵
    // atlas도, 새 값을 아직 보내지 못한 런타임 머티리얼도, 자원을 기다려 옛 값을 쓰는 광원도 없어야
    // 한다.
    bool oldVersionsUsed =
        HasPendingReplaces() || HasPendingAtlasReplaces() || runtimeMaterials_.HasPendingRefresh();
    for (const RenderSceneSubsystem* world : worlds_) {
        oldVersionsUsed = oldVersionsUsed || world->PendingLightResources() != 0;
    }

    // 아직 보내지 못한 profile 갱신이 있으면 렌더러가 옛 profile 텍스처를 쓴다.
    const auto noteOldTextures = [&oldVersionsUsed](const AssetId&, const auto& entry) noexcept {
        oldVersionsUsed = oldVersionsUsed || entry.updateNeeded;
    };
    toonProfiles_.ForEach(noteOldTextures);
    specularProfiles_.ForEach(noteOldTextures);

    bool markerNeeded = runtimeMaterials_.HasUnmarkedRetired();
    for (Retiring& entry : releases_) {
        if (entry.removeInFlight) {
            Free(PoolOf(entry.kind), entry.slot);
            entry.removeInFlight = false;
            entry.removeNeeded = false;
            entry.markerNeeded = true;
        }

        const bool markerOnly = entry.kind == RetiringKind::Texture ||
                                (entry.kind == RetiringKind::Superseded && !oldVersionsUsed);
        if (markerOnly && !entry.markerSet) {
            entry.markerNeeded = true;
        }

        markerNeeded = markerNeeded || entry.markerNeeded;
    }

    if (markerNeeded) {
        MarkRetiring();
    }

    MarkVolumeReleases();

    // 실은 사라진 장면을 앞에서 지운다.
    Array<render::RenderSceneId> kept(allocator_);
    for (usize index = removedScenesInFlight_; index < removedScenes_.Size(); ++index) {
        (void)kept.TryPushBack(removedScenes_[index]);
    }

    removedScenes_ = Move(kept);
    removedScenesInFlight_ = 0;
}

} // namespace rocks
