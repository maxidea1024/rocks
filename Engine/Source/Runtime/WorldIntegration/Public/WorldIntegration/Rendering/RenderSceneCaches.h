#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Meshes/StaticMeshRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks {

// 장면 연결의 실제 렌더 자원이다(Docs/Design/Renderer 23.7절 RS0b4b): 정적 메시 캐시와 머티리얼
// 캐시를 갖고, 텍스처 캐시는 호스트 것을 쓴다(UI·도구 표시와 같이 쓴다).
//
// 사용 예(호스트 — 게임 lane, 프레임마다 에셋 Pump 뒤):
//   caches.HandleNotices(notices);   // 텍스처 캐시 통지는 호스트가 따로 넘긴다
//   caches.Update();                 // 메시 Update → 머티리얼 Update
//   // 종료 hook BeginShutdown: caches.Shutdown();  (텍스처 캐시 Shutdown 전)
//
// 스레드: 게임 lane 전용이다. 수명: manager·lane·textures는 이 객체보다 오래 산다.
class ROCKS_WORLDINTEGRATION_API RenderSceneCaches final : public RenderSceneResources {
public:
    RenderSceneCaches(Allocator& allocator, AssetManager& manager, render::RenderLane& lane,
                      TextureRenderCache& textures) noexcept;

    Result<void> AcquireMesh(AssetId mesh) noexcept override;
    Result<void> AcquireSkinnedMesh(AssetId instance, AssetId mesh) noexcept override;
    Result<void> UpdateSkin(AssetId instance, Span<const SkinningMatrix> pose,
                            Span<const float> morphWeights) noexcept override;
    void ReleaseMesh(AssetId mesh) noexcept override;
    bool FindMesh(AssetId mesh, StaticMeshRenderInfo& out) const noexcept override;
    Result<void> AcquireMaterial(AssetId material) noexcept override;
    void ReleaseMaterial(AssetId material) noexcept override;
    bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept override;
    Result<void> AcquireTexture(AssetId texture) noexcept override;
    void ReleaseTexture(AssetId texture) noexcept override;
    bool FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept override;

    // 메시 버퍼 통지를 넘긴다(바뀐 항목 수).
    uint32 HandleNotices(Span<const render::RenderNotice> notices) noexcept;
    // 메시·머티리얼 캐시를 올린다(텍스처 캐시 Update 뒤에 부른다).
    void Update() noexcept;
    // 머티리얼(텍스처 사용자 놓기) → 메시 순으로 끝낸다.
    void Shutdown() noexcept;

    StaticMeshRenderCache& Meshes() noexcept {
        return meshes_;
    }

    MaterialRenderCache& Materials() noexcept {
        return materials_;
    }

private:
    StaticMeshRenderCache meshes_;
    MaterialRenderCache materials_;
    // 텍스처 캐시는 호스트가 갖는다(머티리얼 캐시와 공유 — Update·통지도 호스트 몫).
    TextureRenderCache& textures_;
};

} // namespace rocks
