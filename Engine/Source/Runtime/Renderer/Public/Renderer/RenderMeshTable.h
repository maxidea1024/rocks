#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/SceneChangeList.h>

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

// 정점 stream location 수다(21.5절 표 0–7, skin 메시 영향 8–11 — 38.5a절 RS12a).
inline constexpr uint32 RenderMeshMaxStreams = 12;
// skin 메시 영향 번호·가중치 location과 둘째 벌(영향 8개)이다.
inline constexpr uint32 RenderMeshBoneIndicesLocation = 8;
inline constexpr uint32 RenderMeshBoneWeightsLocation = 9;
inline constexpr uint32 RenderMeshBoneIndicesExtraLocation = 10;
inline constexpr uint32 RenderMeshBoneWeightsExtraLocation = 11;
// skin 메시 정점당 영향 수(4·8)다.
inline constexpr uint32 RenderMeshInfluencesLow = 4;
inline constexpr uint32 RenderMeshInfluencesHigh = 8;
// 위치 stream location이다(필수, Float3).
inline constexpr uint32 RenderMeshPositionLocation = 0;
// UV 채널 상한이다(MeshDrawConstants.texCoordCount).
inline constexpr uint32 RenderMeshMaxTexCoords = 8;

// 표 안의 메시 하나다(desc의 복사본).
// morph 자료 원소 크기다(38.5c절 RS12c — offsets uint32, entries uint4). 버퍼 안 시작 byte는 그
// 배수다(typed view 원소 단위로 읽는다).
inline constexpr uint64 RenderMorphOffsetBytes = 4;
inline constexpr uint64 RenderMorphEntryBytes = 16;

struct RenderMesh {
    explicit RenderMesh(Allocator& allocator) noexcept : streams(allocator), sections(allocator) {
    }

    Array<RenderVertexStreamDesc> streams;
    RenderIndexBufferDesc indices;
    Array<RenderMeshSection> sections;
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
};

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
// 이상·indexCount가 3의 배수 > 0, texCoordCount ≤ 8, bounds 유한·extent·반지름 ≥ 0. 위반이면
// InvalidArgument다. stream offset은 4 byte, index offset은 index 크기의 배수여야 한다(Vulkan은
// 어긋난 index offset의 그리기를 조용히 무시한다).
ROCKS_RENDERER_API Result<void> ValidateRenderMeshDesc(const RenderMeshDesc& desc) noexcept;

} // namespace rocks::render
