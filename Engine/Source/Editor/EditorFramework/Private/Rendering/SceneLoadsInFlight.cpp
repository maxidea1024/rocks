#include "SceneLoadsInFlight.h"

#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Meshes/MeshRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// viewport 렌더 캐시 로드 셈이다(Docs/Design/RocksStrata 37장 37.16절 STD236).
namespace rocks::editor {

bool SceneLoadsInFlight(const RenderSceneConnection& connection, RenderSceneCaches& caches,
                        const TextureRenderCache& textures) noexcept {
    return connection.HasPendingAssets() ||
           caches.Meshes().CountIn(MeshRenderState::Loading) != 0 ||
           caches.Meshes().CountIn(MeshRenderState::Uploading) != 0 ||
           caches.Materials().CountIn(MaterialRenderState::Loading) != 0 ||
           caches.Materials().CountIn(MaterialRenderState::WaitingTextures) != 0 ||
           textures.CountIn(TextureRenderState::Loading) != 0 ||
           textures.CountIn(TextureRenderState::Uploading) != 0 ||
           // 다시 저장한 에셋의 새 판을 준비하고 있다(49장).
           caches.Materials().NextCount() != 0 || caches.SparseVolumeTextures().NextCount() != 0 ||
           textures.NextCount() != 0;
}

} // namespace rocks::editor
