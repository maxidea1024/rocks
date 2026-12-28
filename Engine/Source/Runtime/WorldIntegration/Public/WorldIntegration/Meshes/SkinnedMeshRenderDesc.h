#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshBounds.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <RenderData/RenderMeshDesc.h>

// 쿠킹 skinned 메시 LOD → 렌더 메시 기술 변환과 morph 정점 순 CSR 변환이다(Docs/Design/Renderer
// 38.5d절 RS12d1). 렌더 메시 버퍼 하나에 LOD 덩어리를 그대로 두고 그 뒤(16 byte 정렬)에 morph
// offsets·entries를 붙인다(SkinnedMeshUploadLayout). 천 섹션(38.5e절 RS12e)의 매핑은 덩어리 안
// stream을 그대로 쓴다.
namespace rocks {

// skinned 렌더 메시 stream 칸 수다(location 0–7 공통, 8·9 영향, 영향 8개면 10·11).
inline constexpr uint32 SkinnedMeshRenderStreamSlots = render::RenderMeshMaxStreams;
// 업로드 버퍼 안 morph 구간 정렬(byte)이다(RenderMorphEntryBytes 배수 — entries typed view 원소).
inline constexpr uint64 SkinnedMeshMorphAlignment = 16;
// CSR 항목 하나의 uint32 수다(render RenderMorphEntryBytes / 4 — x morph 번호, y half2(위치 x·y), z
// half2(위치 z·법선 x), w half2(법선 y·z)).
inline constexpr uint32 SkinnedMorphCsrEntryWords = 4;

// morph target의 정점 순 CSR이다(렌더러 RenderMeshDesc::morphOffsets·morphEntries 배치).
struct SkinnedMorphCsr {
    explicit SkinnedMorphCsr(Allocator& allocator) noexcept
        : offsets(allocator), entries(allocator) {
    }

    // 정점 수 + 1개 prefix다(morph가 없으면 비었다).
    Array<uint32> offsets;
    // 항목마다 SkinnedMorphCsrEntryWords개 uint32다.
    Array<uint32> entries;
};

// 업로드 버퍼 배치다(byte): LOD 덩어리 [0, rawBytes), offsets, entries, 전체 크기(raw view 4 byte
// 배수 — MeshBufferSize 전).
struct SkinnedMeshUploadLayout {
    uint64 offsetsByte = 0;
    uint64 entriesByte = 0;
    uint64 totalBytes = 0;
};

// rawBytes 덩어리 뒤에 csr을 붙인 배치다(morph가 없으면 offsets·entries 구간이 0 byte다).
ROCKS_WORLDINTEGRATION_API SkinnedMeshUploadLayout
SkinnedMeshUploadLayoutOf(uint64 rawBytes, const SkinnedMorphCsr& csr) noexcept;

// lod의 morph별 희소 목록(항목 20 byte: uint32 정점 + Half4 위치 + Half4 법선 — 정점 오름차순)을
// 정점 순 CSR로 바꾼다(정점마다 개수 → prefix → morph 순서대로 채움 — 한 정점 안 morph 번호
// 오름차순). Half4의 w는 버린다. lodBytes는 LOD 덩어리 전체다. morph가 없으면 out은 비었다.
// 오류: InvalidArgument(항목 stream이 덩어리 밖·byteSize ≠ deltaCount × 20·정점 번호 ≥ 정점 수·
// 항목 합이 uint32를 넘음), 할당 실패.
ROCKS_WORLDINTEGRATION_API Result<void> BuildSkinnedMorphCsr(const SkinnedRenderLod& lod,
                                                             Span<const uint8> lodBytes,
                                                             SkinnedMorphCsr& out) noexcept;

// MakeSkinnedMeshRenderDesc의 결과다. desc의 span은 이 객체의 streams·sections를 가리키므로
// 옮기거나 복사하지 않는다.
struct SkinnedMeshRenderStreams {
    explicit SkinnedMeshRenderStreams(Allocator& allocator) noexcept
        : sections(allocator), sectionMaterialIndices(allocator), sectionUvDensities(allocator),
          clothSections(allocator) {
    }

    SkinnedMeshRenderStreams(const SkinnedMeshRenderStreams&) = delete;
    SkinnedMeshRenderStreams& operator=(const SkinnedMeshRenderStreams&) = delete;

    render::RenderVertexStreamDesc streams[SkinnedMeshRenderStreamSlots];
    Array<render::RenderMeshSection> sections;
    Array<uint32> sectionMaterialIndices;
    // section마다 그 slot의 UV 밀도다(StaticMeshRenderStreams와 같다).
    Array<MeshUvDensity> sectionUvDensities;
    Array<render::RenderMeshClothSection> clothSections;
    render::RenderMeshDesc desc;
};

// lod(덩어리가 bulk 버퍼 앞에 그대로 올라 있다)와 메시 확장 bounds로 out을 채운다. 공통 stream은
// MakeStaticMeshRenderDesc와 같고, 영향 번호(UByte4·UShort4)·가중치(UByte4Unorm·UShort4Unorm)
// stream을 location 8·9에 둔다(영향 8개면 같은 stream의 둘째 원소를 10·11 — stride 원소 × 2).
// boneCount는 bone map 크기, morph가 있으면 morphTargetCount와 bulk 안 layout의 offsets·entries
// 구간이다. 오류: InvalidArgument(공통 계약 위반, 영향 수 4·8 아님, 번호·가중치 형식·구간, bone map
// 비었음, morph가 있는데 layout 구간이 정렬되지 않음), 할당 실패.
//
// 사용 예(게임 lane — 버퍼 handle을 예약한 뒤):
//   SkinnedMorphCsr csr(allocator);
//   if (BuildSkinnedMorphCsr(lod, bytes, csr)) {
//       const SkinnedMeshUploadLayout layout = SkinnedMeshUploadLayoutOf(lod.data.rawBytes, csr);
//       SkinnedMeshRenderStreams streams(allocator);
//       auto made = MakeSkinnedMeshRenderDesc(lod, RenderBufferRef{handle.slot}, layout,
//                                             SkeletalMeshExtendedBounds(mesh), streams);
//   }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeSkinnedMeshRenderDesc(const SkinnedRenderLod& lod, render::RenderBufferRef bulk,
                          const SkinnedMeshUploadLayout& layout, const MeshBounds& bounds,
                          SkinnedMeshRenderStreams& out) noexcept;

// lod의 천 섹션(SkinnedRenderLod::clothSections)을 out.clothSections로 옮기고
// out.desc.clothSections가 그것을 가리키게 한다(Renderer 38.5e절 RS12e).
// MakeSkinnedMeshRenderDesc가 desc를 새로 채우므로 그 뒤에 부른다. 섹션 정점 구간은 그 section의
// minVertex·maxVertex이고, 매핑은 bulk 안 같은 byte(덩어리가 버퍼 앞에 그대로 있다)다.
// requiredSimVertices는 매핑을 한 번 훑어 쓰는 시뮬레이션 정점 번호의 최댓값
// + 1이다(첫 영향이 skin만이면 그 정점은 보지 않고, 나머지 영향도 skin만인 칸의 번호는 세지 않는다
// — 천 14.2절 CPU 참조와 같음). 모든 정점이 skin만이면 1이다(천 결과는 정점 하나 이상이면 된다).
// lodBytes는 LOD 덩어리 전체다. 천 섹션이 없으면 out.clothSections는 비었다. 오류:
// InvalidArgument(section 번호 범위 밖·엄격 증가 아님, 빈 section, 영향 수 1·5 아님, 정점 구간이
// 메시 밖, 매핑 stream이 덩어리 밖·4 byte 정렬 아님·byteSize ≠ 정점 수 × 영향 수 × 64), 할당 실패.
//
// 사용 예(MakeSkinnedMeshRenderDesc 뒤):
//   if (auto cloth = MakeSkinnedClothRenderSections(lod, bytes, bulk, streams); !cloth) { ... }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeSkinnedClothRenderSections(const SkinnedRenderLod& lod, Span<const uint8> lodBytes,
                               render::RenderBufferRef bulk,
                               SkinnedMeshRenderStreams& out) noexcept;

} // namespace rocks
