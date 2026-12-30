#include <WorldIntegration/Rendering/SceneLoadsInFlight.h>

#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Meshes/MeshRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneCaches.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

// 렌더 캐시 로드 셈이다(Docs/Design/Renderer 51.4.1절).
namespace rocks {

bool SceneLoadsInFlight(const RenderSceneConnection& connection, RenderSceneCaches& caches,
                        const TextureRenderCache& textures) noexcept {
    return SceneLoadCount(connection, caches, textures) != 0;
}

uint64 SceneLoadCount(const RenderSceneConnection& connection, RenderSceneCaches& caches,
                      const TextureRenderCache& textures) noexcept {
    uint64 count = connection.HasPendingAssets() ? 1 : 0;
    count += caches.Meshes().CountIn(MeshRenderState::Loading);
    count += caches.Meshes().CountIn(MeshRenderState::Uploading);
    count += caches.Materials().CountIn(MaterialRenderState::Loading);
    count += caches.Materials().CountIn(MaterialRenderState::WaitingTextures);
    count += textures.CountIn(TextureRenderState::Loading);
    count += textures.CountIn(TextureRenderState::Uploading);
    // 다시 저장한 에셋의 새 판을 준비하고 있다(49장).
    count += caches.Materials().NextCount();
    count += caches.SparseVolumeTextures().NextCount();
    // 실행 중에 render target의 모양을 바꾸는 것은 읽기가 아니다.
    count += textures.RefreshingCount();
    return count;
}

} // namespace rocks
