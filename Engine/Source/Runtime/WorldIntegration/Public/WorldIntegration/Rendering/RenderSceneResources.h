#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Meshes/MeshRenderInfo.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderInfo.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>
#include <WorldIntegration/Textures/TextureUseRecorder.h>

namespace rocks {

class AssetLease;
class AssetManager;
class TextureRenderCache;

// 놓기를 기다리는 옛 판 수다(종류별 — 먼저 바뀐 것부터 센다).
struct RenderResourceRetired {
    uint32 textures = 0;
    uint32 sparseVolumeTextures = 0;
    uint32 materials = 0;

    bool IsEmpty() const noexcept {
        return textures == 0 && sparseVolumeTextures == 0 && materials == 0;
    }
};

// 한 번의 PublishNext가 바꾼 것이다(Docs/Design/RocksStrata 49.4절).
struct RenderResourceSwap {
    explicit RenderResourceSwap(Allocator& allocator) noexcept
        : textures(allocator), renderTargets(allocator), sparseVolumeTextures(allocator),
          materials(allocator), refilledMaterials(allocator) {
    }

    void Clear() noexcept {
        textures.Clear();
        renderTargets.Clear();
        sparseVolumeTextures.Clear();
        materials.Clear();
        refilledMaterials.Clear();
        retired = RenderResourceRetired{};
    }

    // 새 판으로 바뀐 에셋이다.
    Array<AssetId> textures;
    // 새 GPU 텍스처로 바뀐 실행 중 render target이다.
    Array<RuntimeRenderTargetId> renderTargets;
    Array<AssetId> sparseVolumeTextures;
    Array<AssetId> materials;
    // 텍스처 handle이나 저장하지 않은 기본값만 바뀐 머티리얼이다(profile·SVT 목록은 그대로다).
    // materials와 겹치지 않는다.
    Array<AssetId> refilledMaterials;
    // 이번에 놓기 대기 줄에 들어간 옛 판 수다.
    RenderResourceRetired retired;
};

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

    // 이 자원이 에셋을 manager에서 읽는가다. 다른 AssetManager의 lease는 복제할 수 없으므로(그
    // Registry의 객체다), 거짓이면 AcquireMesh에 held를 주지 않는다 — 자기 manager에 id로 요청한다.
    virtual bool UsesAssetManager(const AssetManager& manager) const noexcept = 0;
    // 메시는 (에셋, LOD, 종류, 판) 키다(Renderer 38.5d절 RS12d2). held는 key.version의 lease다
    // (MeshRenderCache::Acquire).
    virtual Result<void> AcquireMesh(const RenderMeshKey& mesh,
                                     const AssetLease* held) noexcept = 0;
    virtual void ReleaseMesh(const RenderMeshKey& mesh) noexcept = 0;
    virtual bool FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept = 0;
    // 메시 기술을 실은 추가를 packet에 넣었다(제출 전 한 번)·그 packet이 거부됐다(Commit(false)).
    // 거리장 스트리밍 소스의 렌더러 참조다(37.5b절 — 렌더러는 받은 추가마다 소스를 한 번 놓는다).
    virtual void NoteMeshAddSent(const RenderMeshKey& mesh) noexcept = 0;
    virtual void NoteMeshAddUnsent(const RenderMeshKey& mesh) noexcept = 0;
    // kind는 쓰는 쪽이 텍스처의 크기를 TextureUses로 따로 알리는지다(MaterialUserKind). 두 함수에
    // 같은 값을 준다.
    virtual Result<void> AcquireMaterial(AssetId material, MaterialUserKind kind) noexcept = 0;
    virtual void ReleaseMaterial(AssetId material, MaterialUserKind kind) noexcept = 0;
    virtual bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept = 0;
    // 텍스처 에셋과 실행 중 render target을 함께 받는다. kind는 mip이 덜 올라온 텍스처를 쓸 수
    // 있는지다(TextureUserKind). 세 함수에 같은 값을 준다. render target은 늘 모든 mip이 있어 어느
    // 종류든 같다.
    virtual Result<void> AcquireTexture(const RenderTargetRef& texture,
                                        TextureUserKind kind) noexcept = 0;
    virtual void ReleaseTexture(const RenderTargetRef& texture, TextureUserKind kind) noexcept = 0;
    virtual bool FindTexture(const RenderTargetRef& texture, TextureUserKind kind,
                             TextureRenderInfo& out) const noexcept = 0;
    // 텍스처를 쓰는 크기를 적는 곳이다(Docs/Design/TextureStreaming 5.7.4절). 스트리밍하지 않는
    // 자원이면 null이고, 그때 쓰는 쪽은 아무것도 적지 않는다. 수명은 이 자원과 같다.
    virtual TextureUseRecorder* TextureUses() noexcept = 0;
    // world가 새로 쓰기 시작한 뒤 큰 mip이 아직 다 올라오지 않은 텍스처의 수와, 다 올라온 마지막
    // 때의 번호다(TextureStreamer의 SettlingTextures와 SettledRevision). 스트리밍하지 않는 자원이면
    // 둘 다 0이다. 텍스처마다의 번호는 FindTexture가 준다(TextureRenderInfo::settledRevision).
    virtual uint32 SettlingTextures(uint32 world) const noexcept = 0;
    virtual uint64 SettledTextureRevision() const noexcept = 0;
    // render target을 쓰고 읽는 캐시다(RenderTargetScene이 저장소를 붙인다). 쓰기를 받지 않는
    // 자원은 null이다.
    virtual TextureRenderCache* RenderTargetCache() noexcept = 0;
    // render target의 내용 번호 가운데 가장 큰 것이다(TextureRenderInfo::contentRevision). 앞
    // packet과 같으면 연결이 머티리얼을 훑지 않는다.
    virtual uint64 TextureContentEpoch() const noexcept = 0;
    // 쌓인 render target 읽기를 lane에 올린다. 연결이 packet을 낸 뒤에 부른다(거부된 packet은
    // 빼고).
    virtual void PostTextureReads() noexcept = 0;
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

    // --- 새 판(Docs/Design/RocksStrata 49.3·49.4절 — 저장한 에셋을 다시 보이기) ---
    // 준비된 새 판을 텍스처 → SVT → 머티리얼 순으로 보이는 판으로 옮기고 바뀐 것을 out에 쓴다(out을
    // 비우고 시작한다). 머티리얼은 judge가 Publish라고 한 것만 옮긴다. packet을 만들기 시작할 때 한
    // 번만 부른다 — 한 packet 안에서 옛 판과 새 판이 섞이지 않는다.
    virtual void PublishNext(MaterialNextJudge judge, void* context,
                             RenderResourceSwap& out) noexcept = 0;
    // 먼저 바뀐 것부터 count만큼 옛 판을 놓는다. 옛 판을 쓰는 마지막 packet이 렌더 lane에서 끝난
    // 뒤에 부른다.
    virtual void ReleaseRetired(const RenderResourceRetired& count) noexcept = 0;
    // PublishNext가 옮기거나 물어볼 새 판이나 다시 채울 값이 있는가다.
    virtual bool HasReadyNext() const noexcept = 0;
};

} // namespace rocks
