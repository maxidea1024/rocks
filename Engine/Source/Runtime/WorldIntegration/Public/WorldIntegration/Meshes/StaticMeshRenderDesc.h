#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshBounds.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Mesh/StaticMesh/StaticMeshRenderLod.h>
#include <RenderData/RenderMeshDesc.h>

// 쿠킹 정적 메시 LOD → 렌더 메시 기술 변환이다(Docs/Design/Renderer 22.5절·23.7절 RS0b4a). LOD
// 덩어리 전체를 담은 버퍼 하나 안의 stream offset을 21.5절 location 표로 옮긴다.
namespace rocks {

// 렌더 메시 stream 칸 수다(위치 1, tangent·법선 2, UV 쌍 4, 색 1 — 21.5절 location 0–7).
inline constexpr uint32 StaticMeshRenderStreamSlots = 8;
// 렌더 메시가 받는 UV 쌍 수다(location 3–6).
inline constexpr uint32 StaticMeshRenderTexCoordPairs = 4;

// MakeStaticMeshRenderDesc의 결과다. desc의 span은 이 객체의 streams·sections·clusters를 가리키므로
// 옮기거나 복사하지 않는다(필요하면 다시 만든다).
struct StaticMeshRenderStreams {
    explicit StaticMeshRenderStreams(Allocator& allocator) noexcept
        : sections(allocator), clusters(allocator), sectionMaterialIndices(allocator),
          sectionUvDensities(allocator) {
    }

    StaticMeshRenderStreams(const StaticMeshRenderStreams&) = delete;
    StaticMeshRenderStreams& operator=(const StaticMeshRenderStreams&) = delete;

    render::RenderVertexStreamDesc streams[StaticMeshRenderStreamSlots];
    Array<render::RenderMeshSection> sections;
    // 삼각형 묶음이다(MakeStaticMeshRenderClusters가 채운다 — Renderer 36.7.2절 VC8b).
    Array<render::RenderMeshCluster> clusters;
    // section마다 메시 머티리얼 slot 번호다(LOD section materialIndex — 송신기가 인스턴스 section
    // 머티리얼을 고른다).
    Array<uint32> sectionMaterialIndices;
    // section마다 그 slot의 UV 밀도다(MeshRenderCache가 에셋의 slot에서 채운다).
    Array<MeshUvDensity> sectionUvDensities;
    render::RenderMeshDesc desc;
};

// lod(덩어리 data 전체가 bulk 버퍼에 그대로 올라 있다)와 메시 확장 bounds로 out을 채운다.
// - location 0 위치(Float3), 1 tangent·2 법선(tangentBasis 한 stream의 두 원소 — Byte4Snorm stride
//   8, Short4Snorm stride 16), 3–6 UV 쌍(texCoords 원소마다 — Half4·Float4는 두 채널, 마지막
//   Half2·Float2는 한 채널), 7 색(Bgra8Unorm·UByte4Unorm, 없으면 생략).
// - section은 LOD section 순 {firstIndex, triangleCount × 3}이다(인스턴스 section 머티리얼 순서).
// 오류: InvalidArgument(쿠킹 계약 위반 — 위치 형식, tangentBasis 형식, UV 원소 형식·수·홀수
// 채널 위치, 색 형식, index 형식 번호, section 없음, stream 구간이 덩어리 밖, 정점 수 0), 할당
// 실패(out은 그 전까지 바뀐 채다 — 다시 부르면 처음부터 채운다).
//
// 사용 예(게임 lane — 버퍼 handle을 예약한 뒤):
//   StaticMeshRenderStreams streams(allocator);
//   auto made = MakeStaticMeshRenderDesc(mesh.renderData.lods[0], RenderBufferRef{handle.slot},
//                                        StaticMeshExtendedBounds(mesh), streams);
//   if (made) { meshAdd.desc = streams.desc; }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeStaticMeshRenderDesc(const StaticMeshRenderLod& lod, render::RenderBufferRef bulk,
                         const MeshBounds& bounds, StaticMeshRenderStreams& out) noexcept;

// lod 덩어리(bytes = lod.data 전체)의 삼각형 묶음 상자를 out.clusters로 읽고 out.desc.clusters로
// 둔다. MakeStaticMeshRenderDesc 뒤에 부른다(그 함수는 묶음을 비운다). 묶음이 없는 LOD면 비운 채
// 성공이다. 오류: InvalidArgument(구간이 bytes 밖이거나 크기가 상자 배수가 아님), 할당 실패. 묶음
// 수와 상자 값은 렌더러가 메시를 넣을 때 검사한다(ValidateRenderMeshDesc).
//
// 사용 예:
//   if (auto made = MakeStaticMeshRenderClusters(lod, bytes, streams); !made) { return made; }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeStaticMeshRenderClusters(const StaticMeshRenderLod& lod, Span<const uint8> bytes,
                             StaticMeshRenderStreams& out) noexcept;

} // namespace rocks
