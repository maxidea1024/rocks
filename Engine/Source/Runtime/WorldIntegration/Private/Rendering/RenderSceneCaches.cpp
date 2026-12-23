#include <WorldIntegration/Rendering/RenderSceneCaches.h>

namespace rocks {

RenderSceneCaches::RenderSceneCaches(Allocator& allocator, AssetManager& manager,
                                     render::RenderLane& lane,
                                     TextureRenderCache& textures) noexcept
    : meshes_(allocator, manager, lane), materials_(allocator, manager, textures),
      sparseVolumeTextures_(allocator, manager), textures_(textures) {
}

Result<void> RenderSceneCaches::AcquireMesh(const RenderMeshKey& mesh) noexcept {
    return meshes_.Acquire(mesh);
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

Result<void> RenderSceneCaches::AcquireMaterial(AssetId material) noexcept {
    return materials_.Acquire(material);
}

void RenderSceneCaches::ReleaseMaterial(AssetId material) noexcept {
    (void)materials_.Release(material);
}

bool RenderSceneCaches::FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept {
    return materials_.Find(material, out);
}

Result<void> RenderSceneCaches::AcquireTexture(AssetId texture) noexcept {
    return textures_.Acquire(texture);
}

void RenderSceneCaches::ReleaseTexture(AssetId texture) noexcept {
    (void)textures_.Release(texture);
}

bool RenderSceneCaches::FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept {
    return textures_.Find(texture, out);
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
