#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Material/EngineMaterialIds.h>
#include <Object/AssetId.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Rendering/RenderSceneResources.h>

namespace sandbox {

// 장면이 이름을 붙인 머티리얼 하나다.
struct TerrainWorldSceneMaterial {
    rocks::AssetId id;
    rocks::render::RenderMaterialDesc desc;
};

// World를 그리는 self-test 장면의 렌더 자원이다. 엔진 기본 머티리얼과 장면이 준 머티리얼만 있고(늘
// Ready) 나머지 요청은 NotFound다. 지형 장면은 지형과 광원만 있어 다른 자원을 요청하지 않는다.
// defaultMaterial이 가리키는 값과 materials는 이 객체보다 오래 산다.
class TerrainWorldSceneResources final : public rocks::RenderSceneResources {
public:
    explicit TerrainWorldSceneResources(
        const rocks::render::RenderMaterialDesc& defaultMaterial,
        rocks::Span<const TerrainWorldSceneMaterial> materials = {}) noexcept
        : defaultMaterial_(defaultMaterial), materials_(materials) {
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
        return FindDesc(material) != nullptr
                   ? rocks::Result<void>::Success()
                   : rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    void ReleaseMaterial(rocks::AssetId material, rocks::MaterialUserKind kind) noexcept override {
        (void)material;
        (void)kind;
    }

    bool FindMaterial(rocks::AssetId material,
                      rocks::MaterialRenderInfo& out) const noexcept override {
        const rocks::render::RenderMaterialDesc* const desc = FindDesc(material);
        if (desc == nullptr) {
            return false;
        }

        out.state = rocks::MaterialRenderState::Ready;
        out.desc = desc;
        return true;
    }

    rocks::Result<void> AcquireTexture(const rocks::RenderTargetRef& texture,
                                       rocks::TextureUserKind kind) noexcept override {
        (void)kind;
        (void)texture;
        return rocks::Result<void>::Failure(rocks::ErrorCode::NotFound);
    }

    void ReleaseTexture(const rocks::RenderTargetRef& texture,
                        rocks::TextureUserKind kind) noexcept override {
        (void)kind;
        (void)texture;
    }

    bool FindTexture(const rocks::RenderTargetRef& texture, rocks::TextureUserKind kind,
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

    rocks::TextureRenderCache* RenderTargetCache() noexcept override {
        return nullptr;
    }

    // 텍스처가 없으므로 바뀌는 내용도 읽을 것도 없다.
    rocks::uint64 TextureContentEpoch() const noexcept override {
        return 0;
    }

    void PostTextureReads() noexcept override {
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
    const rocks::render::RenderMaterialDesc* FindDesc(rocks::AssetId material) const noexcept {
        if (material == rocks::EngineDefaultSurfaceMaterialId) {
            return &defaultMaterial_;
        }

        for (const TerrainWorldSceneMaterial& entry : materials_) {
            if (entry.id == material) {
                return &entry.desc;
            }
        }

        return nullptr;
    }

    rocks::render::RenderMaterialDesc defaultMaterial_;
    rocks::Span<const TerrainWorldSceneMaterial> materials_;
};

} // namespace sandbox
