#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderMeshDesc.h>

// 메시 렌더 캐시 항목의 키·상태·표시 값이다(Docs/Design/Renderer 23.7절 RS0b4a — MeshRenderCache,
// 38.5d절 RS12d2 — 정적·skinned).
namespace rocks {

// 렌더 메시 종류다(정적 메시 LOD, skinned 메시 LOD — bone map이 LOD마다 달라 LOD마다 렌더 메시
// 하나).
enum class RenderMeshKind : uint8 {
    Static,
    Skinned
};

// 렌더 메시 키다(에셋, LOD, 종류, 판). 정적 메시는 고정 LOD, 자동이면 LOD 0이다(MeshEditor 13.3절
// MXR17 — 화면 크기로 고르기는 RS 후속).
struct RenderMeshKey {
    AssetId asset;
    uint32 lod = 0;
    RenderMeshKind kind = RenderMeshKind::Static;
    // 올릴 에셋 객체다(컴포넌트가 쥔 lease의 AssetLease::Object). 에셋을 다시 저장하면 새 객체라
    // 옛 판과 새 판이 다른 항목이 되고, 새 판이 준비될 때까지 옛 판을 그린다(Docs/Design/
    // RocksStrata 49.5절). null이면 캐시가 에셋을 스스로 요청한다.
    ObjectHandle version{};

    bool IsNull() const noexcept {
        return asset.IsNull();
    }

    bool operator==(const RenderMeshKey&) const noexcept = default;
};

struct RenderMeshKeyHash {
    uint64 operator()(const RenderMeshKey& key) const noexcept {
        const uint64 mesh =
            HashCombine(HashCombine(Hash<Guid>{}(key.asset.value), MixHash(key.lod)),
                        MixHash(static_cast<uint64>(key.kind)));
        return HashCombine(mesh, Hash<ObjectHandle>{}(key.version));
    }
};

// 메시 렌더 항목의 상태다(TextureRenderState와 같은 흐름).
enum class MeshRenderState : uint8 {
    // 에셋을 기다린다.
    Loading,
    // 버퍼 생성 작업을 게시했다(렌더 통지를 기다린다).
    Uploading,
    // 장치 버퍼가 handle에 이어졌다.
    Ready,
    // 로드·변환·생성 실패다(error).
    Failed,
    // LOD가 하나도 없는 빈 메시다(MeshAnimationAssets 5.5.2절 5). 그릴 것도 오류도 없다(로그 없음,
    // buffer null, desc nullptr).
    Empty
};

ROCKS_WORLDINTEGRATION_API const char* MeshRenderStateName(MeshRenderState state) noexcept;

// 메시 렌더 항목의 표시 값이다. desc·sectionMaterialIndices·sectionUvDensities는 Uploading·Ready일
// 때만 있고 그 항목이 지워질 때까지(마지막 Release·Shutdown) 유효하다.
struct MeshRenderInfo {
    MeshRenderState state = MeshRenderState::Loading;
    ErrorCode error = ErrorCode::None;
    // LOD 덩어리 버퍼(Vertex|Index — skinned는 뒤에 morph CSR)다.
    render::RenderHandle buffer;
    const render::RenderMeshDesc* desc = nullptr;
    Span<const uint32> sectionMaterialIndices;
    // section마다 그 머티리얼 slot의 UV 밀도다(sectionMaterialIndices와 같은 순서와 수). 텍스처
    // 스트리밍이 쓴다. 쿠킹이 밀도를 재지 않은 메시는 initialized가 거짓이다.
    Span<const MeshUvDensity> sectionUvDensities;
    // 라이트맵 UV 채널이다(정적 메시만 — UE LightMapCoordinateIndex). 메시에 없는 채널이면
    // 라이트맵을 쓰지 않는다.
    uint32 lightmapTexCoordIndex = 0;
    // 읽을 라이트맵의 LOD 번호다(StaticMeshRenderLod::lightmapLod).
    uint32 lightmapLod = 0;
};

} // namespace rocks
