#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderMeshPolyteData.h>

// 렌더 메시 표다(Docs/Design/Renderer 22.5절 CPU 부분). 렌더 lane 소유이고 장면들이 같이 쓴다. 행 =
// RenderMeshId.slot.index다. 메시 추가는 desc의 목록을 표 안에 복사한다(packet arena는 프레임 뒤
// 사라진다). 인스턴스가 쓰는 동안(사용자 수 > 0)은 지울 수 없다(22.3절 계약 위반).
//
// 사용 예(렌더러 적용 중):
//   if (auto added = meshes.Add(change.id, change.desc); !added) { ... }   // InvalidArgument 등
//   const RenderMesh* mesh = meshes.Find(id);
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
namespace rocks::render {

// 정점 location 표·영향 수·morph 원소 크기 상수는 RenderData/RenderMeshDesc.h다(38.5d절 RS12d1 —
// WorldIntegration 렌더 캐시도 같은 값을 쓴다).

// 표 안의 메시 하나다(desc의 복사본).
struct RenderMesh {
    explicit RenderMesh(Allocator& allocator) noexcept
        : streams(allocator), sections(allocator), clusters(allocator), firstClusters(allocator),
          clusterGroups(allocator), firstClusterGroups(allocator), clothSections(allocator),
          polyteUvDensities(allocator) {
    }

    Array<RenderVertexStreamDesc> streams;
    RenderIndexBufferDesc indices;
    Array<RenderMeshSection> sections;
    // 삼각형 묶음과 section마다 첫 묶음 번호다(없는 메시는 둘 다 비움 — 36.7.2절 VC8b).
    Array<RenderMeshCluster> clusters;
    Array<uint32> firstClusters;
    // section 안에서 RenderMeshClustersPerGroup개씩 합친 상자와 section마다 첫 번호다(고르기를
    // 줄인다).
    Array<RenderMeshCluster> clusterGroups;
    Array<uint32> firstClusterGroups;
    RenderLocalBounds bounds;
    uint32 texCoordCount = 0;
    uint32 vertexCount = 0;
    // skin 메시의 본 수·정점당 영향 수(정적 메시는 0 — 38.5a절 RS12a)다.
    uint32 boneCount = 0;
    uint32 influencesPerVertex = 0;
    // morph target 수와 자료 버퍼다(38.5c절 RS12c — 없으면 0·비움).
    uint32 morphTargetCount = 0;
    RenderMorphBufferDesc morphOffsets;
    RenderMorphBufferDesc morphEntries;
    // 천 섹션이다(38.5e절 RS12e — section 번호 오름차순, 없으면 비움).
    Array<RenderMeshClothSection> clothSections;
    // PolytePageStreaming의 행이다(없으면 NoPolyteMesh).
    uint32 polyteRow = NoPolyteMesh;
    // PolytePageStreaming::AttachmentsOf다(조립 메시가 아니면 0).
    uint32 polyteAttachments = 0;
    // 정점이 바뀔 수 있어 인스턴스가 bounds 갱신을 받는다(Docs/Design/DynamicMesh 4.4절).
    bool hasDynamicVertices = false;
    // 섹션마다 UV 밀도 넷을 half로 담은 uint 둘이다(Shared/PolyteVisibilityLayout.h의 배치). 메시에
    // Polyte가 없거나 밀도를 모르면 비어 있다.
    Array<uint32> polyteUvDensities;
};

// 메시의 section번 구획이 천이면 그 천 자료이고, 아니면 null이다(38.5e절 RS12e).
inline const RenderMeshClothSection* FindRenderClothSection(const RenderMesh& mesh,
                                                            uint32 section) noexcept {
    for (const RenderMeshClothSection& cloth : mesh.clothSections) {
        if (cloth.section == section) {
            return &cloth;
        }
    }

    return nullptr;
}

class ROCKS_RENDERER_API RenderMeshTable {
public:
    explicit RenderMeshTable(Allocator& allocator) noexcept;

    RenderMeshTable(const RenderMeshTable&) = delete;
    RenderMeshTable& operator=(const RenderMeshTable&) = delete;

    // adds의 메시를 넣을 행 용량을 확보한다(RenderIdIndexLimit를 넘는 index는 세지 않는다 — Add가
    // 거부한다). desc 목록 복사 용량은 확보하지 않는다. 오류: 할당 실패(표는 그대로).
    Result<void> Reserve(Span<const RenderMeshAdd> adds) noexcept;

    // desc를 검사해 메시를 넣는다. 오류: InvalidArgument(null id, RenderIdIndexLimit 이상 index,
    // desc 위반 — ValidateRenderMeshDesc), AlreadyExists(같은 index가 살아 있음), StaleHandle(그
    // index의 지난 generation 이하), 할당 실패(표는 그대로).
    Result<void> Add(RenderMeshId id, const RenderMeshDesc& desc) noexcept;

    // 메시를 지운다. 오류: StaleHandle(살아 있지 않은 id·다른 generation), Busy(인스턴스 사용자가
    // 남음 — 메시는 남는다).
    Result<void> Remove(RenderMeshId id) noexcept;

    // 살아 있는 메시다(없으면 nullptr).
    const RenderMesh* Find(RenderMeshId id) const noexcept;

    bool Contains(RenderMeshId id) const noexcept {
        return Find(id) != nullptr;
    }

    // 메시가 등록된 Polyte 행과 그 붙임 표의 자리(PolytePageStreaming::AttachmentsOf)다(살아 있는
    // id 전제 — 아니면 Fatal). Add 바로 뒤에 부른다.
    void SetPolyteRow(RenderMeshId id, uint32 row, uint32 attachments) noexcept;

    // 인스턴스 사용자 수를 올리고 내린다(살아 있는 id 전제 — 아니면 Fatal).
    void AddUser(RenderMeshId id) noexcept;
    void RemoveUser(RenderMeshId id) noexcept;

    uint32 UserCount(RenderMeshId id) const noexcept;

    // 살아 있는 메시 수다.
    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

private:
    bool IsLive(RenderMeshId id) const noexcept;

    Allocator* allocator_;
    Array<uint32> generations_;
    Array<bool> alive_;
    Array<uint32> users_;
    Array<RenderMesh> meshes_;
    uint32 liveCount_ = 0;
};

// RenderMeshDesc 계약 검사다(22.5절·21.5절): 위치 stream(location 0, Float3) 필수, location < 8이고
// 겹치지 않음, stream마다 버퍼 있음·stride > 0, index 버퍼 있음·형식 유효, section 하나
// 이상·indexCount가 3의 배수·삼각형이 있는 section 하나 이상, texCoordCount ≤ 8, bounds
// 유한·extent·반지름 ≥ 0. 위반이면 InvalidArgument다. stream offset은 4 byte, index offset은 index
// 크기의 배수여야 한다(Vulkan은 어긋난 index offset의 그리기를 조용히 무시한다). 천 섹션(38.5e절
// RS12e)은 skinned 메시·정점 수 있음, section 번호 범위 안·엄격 증가, dataIndex 중복 없음, 영향 수
// 1·5, 정점 구간이 비지 않고 메시 정점 안, requiredSimVertices > 0, 매핑 버퍼 있음·시작 byte 4의
// 배수여야 한다. 거리장(37.5b절 RD2a)은 정적 메시만이고 ValidateRenderMeshDistanceField를 통과해야
// 한다. 카드(37.5f절 RD3b)는 거리장이 있는 메시만이고 ValidateRenderMeshCards를 통과해야 한다.
// Polyte는 ValidateRenderMeshPolyte를 통과하고 본의 수가 메시와 같아야 하며, morph와 천 섹션이 있는
// 메시에는 붙지 않는다(Docs/Design/Polyte 8.1절). 묶음(36.7.2절 VC8b)은 정적 메시만 갖고, 수가
// section 묶음 수의 합이며 상자가 유한하고 min ≤ max여야 한다.
ROCKS_RENDERER_API Result<void> ValidateRenderMeshDesc(const RenderMeshDesc& desc) noexcept;

} // namespace rocks::render
