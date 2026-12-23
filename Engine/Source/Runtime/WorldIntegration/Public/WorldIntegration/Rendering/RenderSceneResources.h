#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Meshes/MeshRenderInfo.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderInfo.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>

namespace rocks {

// 장면 연결이 쓰는 렌더 자원 접근이다(Docs/Design/Renderer 23.7절 RS0b4b). 실제 구현은
// RenderSceneCaches(MeshRenderCache·MaterialRenderCache·TextureRenderCache — 텍스처는 지정
// cube, Renderer 30.3절 RS7b5a·SparseVolumeTextureRenderCache — 48.9절 10)이고, 시험은 가짜
// 구현으로 장면·연결 규칙을 본다. Acquire·Release는 사용자 수 규칙(캐시와 같다)이고, Find의 desc는
// Release 전까지 유효하다.
//
// 스레드: 게임 lane 전용이다.
class RenderSceneResources {
public:
    virtual ~RenderSceneResources() = default;

    // 메시는 (에셋, LOD, 종류) 키다(Renderer 38.5d절 RS12d2).
    virtual Result<void> AcquireMesh(const RenderMeshKey& mesh) noexcept = 0;
    virtual void ReleaseMesh(const RenderMeshKey& mesh) noexcept = 0;
    virtual bool FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept = 0;
    // 메시 기술을 실은 추가를 packet에 넣었다(제출 전 한 번)·그 packet이 거부됐다(Commit(false)).
    // 거리장 스트리밍 소스의 렌더러 참조다(37.5b절 — 렌더러는 받은 추가마다 소스를 한 번 놓는다).
    virtual void NoteMeshAddSent(const RenderMeshKey& mesh) noexcept = 0;
    virtual void NoteMeshAddUnsent(const RenderMeshKey& mesh) noexcept = 0;
    virtual Result<void> AcquireMaterial(AssetId material) noexcept = 0;
    virtual void ReleaseMaterial(AssetId material) noexcept = 0;
    virtual bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept = 0;
    virtual Result<void> AcquireTexture(AssetId texture) noexcept = 0;
    virtual void ReleaseTexture(AssetId texture) noexcept = 0;
    virtual bool FindTexture(AssetId texture, TextureRenderInfo& out) const noexcept = 0;
    // sparse volume texture(Renderer 48.9절 10 — SVT3b)다. NoteSparseVolumeTextureAddSent는 그
    // desc를 실은 추가를 BuildFrame이 packet에 넣었을 때(제출 전) 한 번,
    // NoteSparseVolumeTextureAddUnsent는 그 packet이 거부됐을 때(Commit(false)) 한 번이다
    // (스트리밍 소스의 렌더러 참조 — 렌더러는 받은 추가마다 소스를 한 번 놓는다).
    virtual Result<void> AcquireSparseVolumeTexture(AssetId svt) noexcept = 0;
    virtual void ReleaseSparseVolumeTexture(AssetId svt) noexcept = 0;
    virtual bool FindSparseVolumeTexture(AssetId svt,
                                         SparseVolumeTextureRenderInfo& out) const noexcept = 0;
    virtual void NoteSparseVolumeTextureAddSent(AssetId svt) noexcept = 0;
    virtual void NoteSparseVolumeTextureAddUnsent(AssetId svt) noexcept = 0;
};

} // namespace rocks
