#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/MaterialVertexLayout.h>

namespace rocks::render {

// subsection 칸 수 하한·상한(UE 지형 subsection 크기 7·15·31·63·127·255)과 subsection 수 상한(한 변
// — UE NumSubsections 1 또는 2)이다.
inline constexpr uint32 TerrainMinSubsectionSizeQuads = 7;
inline constexpr uint32 TerrainMaxSubsectionSizeQuads = 255;
inline constexpr uint32 TerrainMaxSubsections = 2;
// subsection 칸 수 상한(UE 255)의 LOD 수다(정점 256 → LOD 0–7).
inline constexpr uint32 TerrainMaxLodCount = 8;

// 지형 component의 최대 LOD다(UE CeilLogTwo(SubsectionSizeQuads + 1) − 1 —
// LandscapeRender.cpp:1393). subsectionSizeQuads는 2^n − 1이다.
ROCKS_RENDERER_API int32 TerrainMaxLodIndex(uint32 subsectionSizeQuads) noexcept;

// index가 32 bit인가다(UE 정점 수 > 65535 — LandscapeRender.cpp:3507).
constexpr bool TerrainUses32BitIndices(uint64 vertexCount) noexcept {
    return vertexCount > NumericLimits<uint16>::Max();
}

// LOD 하나의 index 범위(index 단위)다.
struct TerrainLodIndexRange {
    uint32 first = 0;
    uint32 count = 0;
};

// (subsection 정점 수, subsection 수)마다 지형 component들이 함께 쓰는 정점·LOD별 index 자료다
// (Docs/Design/Renderer 45.2.3·45.2.7절 TNR1b1 — UE FLandscapeSharedBuffers). 정점은 UByte4(x, y,
// subX, subY)이고 순서는 subY → subX → y → x다. LOD n의 index는 xy가 0…(SubsectionSizeVerts >> n)
// − 1인 정점 격자의 사각형마다 삼각형 둘 (i00, i11, i10)·(i00, i01, i11)이다(UE winding 그대로).
// index 자료는 LOD 순으로 이어 두고 lods[n]이 그 범위다. GPU에는 이은 index 버퍼 하나로
// 올린다(TerrainGeometryCache — 45.2.10절).
//
// 사용 예:
//   TerrainSharedGeometry geometry(allocator);
//   if (auto built = BuildTerrainSharedGeometry(63, 2, geometry); built) {
//       const TerrainLodIndexRange lod2 = geometry.lods[2];
//   }
struct TerrainSharedGeometry {
    explicit TerrainSharedGeometry(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator) {
    }

    // 정점마다 4 byte(x, y, subX, subY)다.
    Array<uint8> vertices;
    // index마다 2 byte(16 bit) 또는 4 byte(32 bit), little endian이다.
    Array<uint8> indices;
    uint32 vertexCount = 0;
    bool use32BitIndices = false;
    uint32 lodCount = 0;
    TerrainLodIndexRange lods[TerrainMaxLodCount];
};

// 공유 기하를 만든다. 오류: subsectionSizeQuads가 UE 크기(7·15·31·63·127·255)가 아니거나
// numSubsections가 1·2가 아니면 InvalidArgument, 할당 실패(out은 비운다).
ROCKS_RENDERER_API Result<void> BuildTerrainSharedGeometry(uint32 subsectionSizeQuads,
                                                           uint32 numSubsections,
                                                           TerrainSharedGeometry& out) noexcept;

// 지형 정점 하나의 byte 수다(UByte4 — x, y, subX, subY).
inline constexpr uint32 TerrainVertexStride = 4;

// 지형 정점 입력의 장치 정점 배치다(Docs/Design/Renderer 45.2.10절 TNR1b3b1): location 0(위치)
// UByte4(정수 — 셰이더 uint4), stride 4, 공유 기하 정점 버퍼 stream 하나다. 위치 전용·머티리얼
// pass가 같은 배치를 쓴다(지형 셰이더는 location 0만 읽는다).
//
// 사용 예:
//   MaterialVertexLayout layout;
//   BuildTerrainVertexLayout(layout);   // layout.attributes[0].format == UByte4
ROCKS_RENDERER_API void BuildTerrainVertexLayout(MaterialVertexLayout& out) noexcept;

} // namespace rocks::render
