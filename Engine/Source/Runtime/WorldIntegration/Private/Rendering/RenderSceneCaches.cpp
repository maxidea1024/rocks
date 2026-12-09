#include <WorldIntegration/Rendering/RenderSceneCaches.h>

namespace rocks {

RenderSceneCaches::RenderSceneCaches(Allocator& allocator, AssetManager& manager,
                                     render::RenderLane& lane,
                                     TextureRenderCache& textures) noexcept
    : meshes_(allocator, manager, lane), materials_(allocator, manager, textures),
      textures_(textures) {
}

Result<void> RenderSceneCaches::AcquireMesh(AssetId mesh) noexcept {
    return meshes_.Acquire(mesh);
}

Result<void> RenderSceneCaches::AcquireSkinnedMesh(AssetId instance, AssetId mesh) noexcept {
    return meshes_.Acquire(instance, mesh);
}

Result<void> RenderSceneCaches::UpdateSkin(AssetId instance, Span<const SkinningMatrix> pose,
                                           Span<const float> morphWeights) noexcept {
    return meshes_.UpdateSkin(instance, pose, morphWeights);
}

void RenderSceneCaches::ReleaseMesh(AssetId mesh) noexcept {
    (void)meshes_.Release(mesh);
}

bool RenderSceneCaches::FindMesh(AssetId mesh, StaticMeshRenderInfo& out) const noexcept {
    return meshes_.Find(mesh, out);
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

uint32 RenderSceneCaches::HandleNotices(Span<const render::RenderNotice> notices) noexcept {
    return meshes_.HandleNotices(notices);
}

void RenderSceneCaches::Update() noexcept {
    (void)meshes_.Update();
    (void)materials_.Update();
}

void RenderSceneCaches::Shutdown() noexcept {
    materials_.Shutdown();
    meshes_.Shutdown();
}

} // namespace rocks
