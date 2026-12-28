#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Material/EngineMaterialIds.h>
#include <Object/AssetId.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>

namespace sandbox {

// 장면 TW의 렌더 자원이다. 엔진 기본 머티리얼만 있고(늘 Ready) 나머지 요청은 NotFound다 — 장면에
// 지형과 광원만 있어 다른 자원을 요청하지 않는다. defaultMaterial이 가리키는 값은 이 객체보다 오래
// 산다.
class TerrainWorldSceneResources final : public rocks::RenderSceneResources {
public:
    explicit TerrainWorldSceneResources(
        const rocks::render::RenderMaterialDesc& defaultMaterial) noexcept
        : defaultMaterial_(defaultMaterial) {
    }

    // 에셋을 읽지 않는 자원이라 어느 manager의 lease도 받지 않는다.
    bool UsesAssetManager(const rocks::AssetManager& manager) const noexcept override {
        (void)manager;
        return false;
    }

    rocks::Result<void> AcquireMesh(const rocks::RenderMeshKey& mesh,
                                    const rocks::AssetLease* held) noexcept override {
        (void)mesh;
        (void)held;
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    void ReleaseMesh(const rocks::RenderMeshKey& mesh) noexcept override {
        (void)mesh;
    }

    bool FindMesh(const rocks::RenderMeshKey& mesh,
                  rocks::MeshRenderInfo& out) const noexcept override {
        (void)mesh;
        (void)out;
        return false;
    }

    void NoteMeshAddSent(const rocks::RenderMeshKey& mesh) noexcept override {
        (void)mesh;
    }

    void NoteMeshAddUnsent(const rocks::RenderMeshKey& mesh) noexcept override {
        (void)mesh;
    }

    rocks::Result<void> AcquireMaterial(rocks::AssetId material,
                                        rocks::MaterialUserKind kind) noexcept override {
        (void)kind;
        return material == rocks::EngineDefaultSurfaceMaterialId
                   ? rocks::Result<void>::Success()
                   : rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    void ReleaseMaterial(rocks::AssetId material, rocks::MaterialUserKind kind) noexcept override {
        (void)material;
        (void)kind;
    }

    bool FindMaterial(rocks::AssetId material,
                      rocks::MaterialRenderInfo& out) const noexcept override {
        if (material != rocks::EngineDefaultSurfaceMaterialId) {
            return false;
        }

        out.state = rocks::MaterialRenderState::Ready;
        out.desc = &defaultMaterial_;
        return true;
    }

    rocks::Result<void> AcquireTexture(rocks::AssetId texture,
                                       rocks::TextureUserKind kind) noexcept override {
        (void)kind;
        (void)texture;
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    void ReleaseTexture(rocks::AssetId texture, rocks::TextureUserKind kind) noexcept override {
        (void)kind;
        (void)texture;
    }

    bool FindTexture(rocks::AssetId texture, rocks::TextureUserKind kind,
                     rocks::TextureRenderInfo& out) const noexcept override {
        (void)kind;
        (void)texture;
        (void)out;
        return false;
    }

    rocks::TextureUseRecorder* TextureUses() noexcept override {
        return nullptr;
    }

    // 텍스처를 스트리밍하지 않으므로 큰 mip을 기다리는 것도, 다 올라온 때도 없다.
    rocks::uint32 SettlingTextures(rocks::uint32 world) const noexcept override {
        (void)world;
        return 0;
    }

    rocks::uint64 SettledTextureRevision() const noexcept override {
        return 0;
    }

    rocks::Result<void> AcquireSparseVolumeTexture(rocks::AssetId svt) noexcept override {
        (void)svt;
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    void ReleaseSparseVolumeTexture(rocks::AssetId svt) noexcept override {
        (void)svt;
    }

    bool
    FindSparseVolumeTexture(rocks::AssetId svt,
                            rocks::SparseVolumeTextureRenderInfo& out) const noexcept override {
        (void)svt;
        (void)out;
        return false;
    }

    void NoteSparseVolumeTextureAddSent(rocks::AssetId svt) noexcept override {
        (void)svt;
    }

    void NoteSparseVolumeTextureAddUnsent(rocks::AssetId svt) noexcept override {
        (void)svt;
    }

    // 자원이 바뀌지 않으므로 새 판도 거둘 판도 없다.
    void PublishNext(rocks::MaterialNextJudge judge, void* context,
                     rocks::RenderResourceSwap& out) noexcept override {
        (void)judge;
        (void)context;
        out.Clear();
    }

    void ReleaseRetired(const rocks::RenderResourceRetired& count) noexcept override {
        (void)count;
    }

    bool HasReadyNext() const noexcept override {
        return false;
    }

private:
    rocks::render::RenderMaterialDesc defaultMaterial_;
};

} // namespace sandbox
