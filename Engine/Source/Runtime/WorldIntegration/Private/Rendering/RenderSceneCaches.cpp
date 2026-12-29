#include <WorldIntegration/Rendering/RenderSceneCaches.h>

#include <Core/Diagnostics/Log.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneCaches{"WorldIntegration.RenderScene"};

} // namespace

RenderSceneCaches::RenderSceneCaches(Allocator& allocator, AssetManager& manager,
                                     render::RenderLane& lane,
                                     TextureRenderCache& textures) noexcept
    : meshes_(allocator, manager, lane), materials_(allocator, manager, textures),
      sparseVolumeTextures_(allocator, manager), textures_(textures) {
}

bool RenderSceneCaches::UsesAssetManager(const AssetManager& manager) const noexcept {
    return meshes_.UsesAssetManager(manager);
}

Result<void> RenderSceneCaches::AcquireMesh(const RenderMeshKey& mesh,
                                            const AssetLease* held) noexcept {
    return meshes_.Acquire(mesh, held);
}

void RenderSceneCaches::ReleaseMesh(const RenderMeshKey& mesh) noexcept {
    (void)meshes_.Release(mesh);
}

bool RenderSceneCaches::FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept {
    return meshes_.Find(mesh, out);
}

void RenderSceneCaches::NoteMeshAddSent(const RenderMeshKey& mesh) noexcept {
    meshes_.NoteAddSent(mesh);
}

void RenderSceneCaches::NoteMeshAddUnsent(const RenderMeshKey& mesh) noexcept {
    meshes_.NoteAddUnsent(mesh);
}

Result<void> RenderSceneCaches::AcquireMaterial(AssetId material, MaterialUserKind kind) noexcept {
    return materials_.Acquire(material, kind);
}

void RenderSceneCaches::ReleaseMaterial(AssetId material, MaterialUserKind kind) noexcept {
    (void)materials_.Release(material, kind);
}

bool RenderSceneCaches::FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept {
    return materials_.Find(material, out);
}

Result<void> RenderSceneCaches::AcquireTexture(const RenderTargetRef& texture,
                                               TextureUserKind kind) noexcept {
    return textures_.Acquire(texture, kind);
}

void RenderSceneCaches::ReleaseTexture(const RenderTargetRef& texture,
                                       TextureUserKind kind) noexcept {
    (void)textures_.Release(texture, kind);
}

bool RenderSceneCaches::FindTexture(const RenderTargetRef& texture, TextureUserKind kind,
                                    TextureRenderInfo& out) const noexcept {
    return textures_.Find(texture, out, kind);
}

TextureUseRecorder* RenderSceneCaches::TextureUses() noexcept {
    return &textures_.Streamer();
}

uint32 RenderSceneCaches::SettlingTextures(uint32 world) const noexcept {
    return textures_.Streamer().SettlingTextures(world);
}

uint64 RenderSceneCaches::SettledTextureRevision() const noexcept {
    return textures_.Streamer().SettledRevision();
}

uint64 RenderSceneCaches::TextureContentEpoch() const noexcept {
    return textures_.ContentEpoch();
}

void RenderSceneCaches::PostTextureReads() noexcept {
    textures_.PostRenderTargetReads();
}

Result<void> RenderSceneCaches::AcquireSparseVolumeTexture(AssetId svt) noexcept {
    return sparseVolumeTextures_.Acquire(svt);
}

void RenderSceneCaches::ReleaseSparseVolumeTexture(AssetId svt) noexcept {
    (void)sparseVolumeTextures_.Release(svt);
}

bool RenderSceneCaches::FindSparseVolumeTexture(AssetId svt,
                                                SparseVolumeTextureRenderInfo& out) const noexcept {
    return sparseVolumeTextures_.Find(svt, out);
}

void RenderSceneCaches::NoteSparseVolumeTextureAddSent(AssetId svt) noexcept {
    sparseVolumeTextures_.NoteAddSent(svt);
}

void RenderSceneCaches::NoteSparseVolumeTextureAddUnsent(AssetId svt) noexcept {
    sparseVolumeTextures_.NoteAddUnsent(svt);
}

void RenderSceneCaches::PublishNext(MaterialNextJudge judge, void* context,
                                    RenderResourceSwap& out) noexcept {
    out.Clear();
    if (!textures_.HasReadyNext() && textures_.UnreportedRetired() == 0 &&
        sparseVolumeTextures_.NextCount() == 0 && materials_.NextCount() == 0 &&
        !materials_.HasBlankTextures() && !materials_.HasDraftChanges()) {
        return;
    }

    // 자리를 먼저 잡는다 — 텍스처만 바뀌고 그것을 쓰는 머티리얼을 알리지 못하면 렌더러가 옛
    // handle을 계속 쓴다.
    if (!out.textures.TryEnsureCapacity(textures_.Count()) ||
        !out.renderTargets.TryEnsureCapacity(textures_.Count()) ||
        !out.sparseVolumeTextures.TryEnsureCapacity(sparseVolumeTextures_.Count()) ||
        !out.materials.TryEnsureCapacity(materials_.Count()) ||
        !out.refilledMaterials.TryEnsureCapacity(materials_.Count())) {
        Log::Error(LogRenderSceneCaches,
                   "Refreshed assets could not be shown (out of memory); this is tried again next "
                   "frame");
        return;
    }

    out.retired.textures = textures_.PublishNext(out.textures, out.renderTargets);
    out.retired.sparseVolumeTextures = sparseVolumeTextures_.PublishNext(out.sparseVolumeTextures);
    out.retired.materials = materials_.PublishNext(out.textures.View(), judge, context,
                                                   out.materials, out.refilledMaterials);
}

void RenderSceneCaches::ReleaseRetired(const RenderResourceRetired& count) noexcept {
    // 머티리얼이 먼저다(텍스처 사용자를 놓는다).
    materials_.ReleaseRetired(count.materials);
    sparseVolumeTextures_.ReleaseRetired(count.sparseVolumeTextures);
    textures_.ReleaseRetired(count.textures);
}

bool RenderSceneCaches::HasReadyNext() const noexcept {
    return textures_.HasReadyNext() || sparseVolumeTextures_.HasReadyNext() ||
           materials_.HasReadyNext() || materials_.HasDraftChanges();
}

uint32 RenderSceneCaches::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    return meshes_.HandleNotices(notices);
}

void RenderSceneCaches::Update() noexcept {
    (void)meshes_.Update();
    (void)materials_.Update();
    (void)sparseVolumeTextures_.Update();
}

void RenderSceneCaches::Shutdown() noexcept {
    materials_.Shutdown();
    meshes_.Shutdown();
    sparseVolumeTextures_.Shutdown();
}

} // namespace rocks
