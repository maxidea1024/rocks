#include "SceneLoadsInFlight.h"

#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Meshes/MeshRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// viewport 렌더 캐시 로드 셈이다(Docs/Design/RocksStrata 37장 37.16절 STD236).
namespace rocks::editor {

bool SceneLoadsInFlight(RenderSceneCaches& caches, const TextureRenderCache& textures) noexcept {
    return caches.Meshes().CountIn(MeshRenderState::Loading) != 0 ||
           caches.Meshes().CountIn(MeshRenderState::Uploading) != 0 ||
           caches.Materials().CountIn(MaterialRenderState::Loading) != 0 ||
           caches.Materials().CountIn(MaterialRenderState::WaitingTextures) != 0 ||
           textures.CountIn(TextureRenderState::Loading) != 0 ||
           textures.CountIn(TextureRenderState::Uploading) != 0;
}

} // namespace rocks::editor
