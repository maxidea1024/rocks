#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Meshes/StaticMeshRenderInfo.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

struct SkinningMatrix;

// 장면 연결이 쓰는 렌더 자원 접근이다(Docs/Design/Renderer 23.7절 RS0b4b). 실제 구현은
// RenderSceneCaches(StaticMeshRenderCache·MaterialRenderCache·TextureRenderCache — 텍스처는 지정
// cube, Renderer 30.3절 RS7b5a)이고, 시험은 가짜 구현으로 장면·연결
// 규칙을 본다. Acquire·Release는 사용자 수 규칙(캐시와 같다)이고, Find의 desc는 Release 전까지
// 유효하다.
//
// 스레드: 게임 lane 전용이다.
class RenderSceneResources {
public:
    virtual ~RenderSceneResources() = default;

    virtual Result<void> AcquireMesh(AssetId mesh) noexcept = 0;
    virtual Result<void> AcquireSkinnedMesh(AssetId, AssetId) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
    virtual Result<void> UpdateSkin(AssetId, Span<const SkinningMatrix>,
                                    Span<const float>) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
    virtual void ReleaseMesh(AssetId mesh) noexcept = 0;
    virtual bool FindMesh(AssetId mesh, StaticMeshRenderInfo& out) const noexcept = 0;
    virtual Result<void> AcquireMaterial(AssetId material) noexcept = 0;
    virtual void ReleaseMaterial(AssetId material) noexcept = 0;
    virtual bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept = 0;
    virtual Result<void> AcquireTexture(AssetId texture) noexcept = 0;
    virtual void ReleaseTexture(AssetId texture) noexcept = 0;
    virtual bool FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept = 0;
};

} // namespace rocks
