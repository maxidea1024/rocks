#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Meshes/MeshRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

namespace rocks {

// 장면 연결의 실제 렌더 자원이다(Docs/Design/Renderer 23.7절 RS0b4b): 정적 메시 캐시·머티리얼
// 캐시·SVT 캐시(48.9절 10)를 갖고, 텍스처 캐시는 호스트 것을 쓴다(UI·도구 표시와 같이 쓴다).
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

    bool UsesAssetManager(const AssetManager& manager) const noexcept override;
    Result<void> AcquireMesh(const RenderMeshKey& mesh, const AssetLease* held) noexcept override;
    void ReleaseMesh(const RenderMeshKey& mesh) noexcept override;
    bool FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept override;
    void NoteMeshAddSent(const RenderMeshKey& mesh) noexcept override;
    void NoteMeshAddUnsent(const RenderMeshKey& mesh) noexcept override;
    Result<void> AcquireMaterial(AssetId material, MaterialUserKind kind) noexcept override;
    void ReleaseMaterial(AssetId material, MaterialUserKind kind) noexcept override;
    bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept override;
    Result<void> AcquireTexture(const RenderTargetRef& texture,
                                TextureUserKind kind) noexcept override;
    void ReleaseTexture(const RenderTargetRef& texture, TextureUserKind kind) noexcept override;
    bool FindTexture(const RenderTargetRef& texture, TextureUserKind kind,
                     TextureRenderInfo& out) const noexcept override;
    TextureUseRecorder* TextureUses() noexcept override;
    uint32 SettlingTextures(uint32 world) const noexcept override;
    uint64 SettledTextureRevision() const noexcept override;
    TextureRenderCache* RenderTargetCache() noexcept override {
        return &textures_;
    }

    uint64 TextureContentEpoch() const noexcept override;
    void PostTextureReads() noexcept override;
    Result<void> AcquireSparseVolumeTexture(AssetId svt) noexcept override;
    void ReleaseSparseVolumeTexture(AssetId svt) noexcept override;
    bool FindSparseVolumeTexture(AssetId svt,
                                 SparseVolumeTextureRenderInfo& out) const noexcept override;
    void NoteSparseVolumeTextureAddSent(AssetId svt) noexcept override;
    void NoteSparseVolumeTextureAddUnsent(AssetId svt) noexcept override;
    void PublishNext(MaterialNextJudge judge, void* context,
                     RenderResourceSwap& out) noexcept override;
    void ReleaseRetired(const RenderResourceRetired& count) noexcept override;
    bool HasReadyNext() const noexcept override;

    // 메시 버퍼 통지를 넘긴다(바뀐 항목 수).
    uint32 HandleNotices(Span<const render::RenderNotice> notices) noexcept;
    // 메시·머티리얼·SVT 캐시를 올린다(텍스처 캐시 Update 뒤에 부른다).
    void Update() noexcept;
    // 머티리얼(텍스처 사용자 놓기) → 메시 → SVT 순으로 끝낸다.
    void Shutdown() noexcept;

    MeshRenderCache& Meshes() noexcept {
        return meshes_;
    }

    MaterialRenderCache& Materials() noexcept {
        return materials_;
    }

    SparseVolumeTextureRenderCache& SparseVolumeTextures() noexcept {
        return sparseVolumeTextures_;
    }

private:
    MeshRenderCache meshes_;
    MaterialRenderCache materials_;
    SparseVolumeTextureRenderCache sparseVolumeTextures_;
    // 텍스처 캐시는 호스트가 갖는다(머티리얼 캐시와 공유 — Update·통지도 호스트 몫).
    TextureRenderCache& textures_;
};

} // namespace rocks
