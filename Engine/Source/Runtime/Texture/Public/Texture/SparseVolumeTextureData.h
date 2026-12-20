#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <Meta/Annotations.h>

// sparse volume texture(SVT)의 쿠킹 데이터다(Docs/Design/Renderer 48.7절 SVT1, UE 5.8
// Engine/Classes/SparseVolumeTexture/SparseVolumeTexture.h). 형식 상수·voxel 읽기/쓰기·좌표 묶음·
// tile layout은 GraphicsTypes/SparseVolumeTextureFormat.h(렌더러와 같이 쓴다 — 48.8절 1)다. 볼륨은
// 16³ voxel tile(page)로 나뉘고, 데이터가 있는 page만 tile을 가진다. tile은 둘레 1 voxel 테두리를
// 덧대 18³으로 저장한다. 속성은 둘(A·B)이고 속성마다 형식과 fallback 값(데이터 없는 곳의 값)을
// 가진다. mip은 page table 해상도가 1이 될 때까지 있고 맨 위 mip의 page 하나(root)는 항상 상주한다.
//
// 사용 예:
//   SparseVolumeTextureHeader header = MakeSparseVolumeTextureHeader(
//       IntVec3(0, 0, 0), IntVec3(40, 20, 10), graphics::PixelFormat::R16Float,
//       graphics::PixelFormat::Unknown, Vec4(), Vec4());
//   // header.pageTableResolution == (4, 2, 1) — 40/16 올림 3 → 2의 거듭제곱 4
//   if (!ValidateSparseVolumeTextureHeader(header)) { ... }
namespace rocks {

// SVT 한 프레임의 크기·형식이다(UE UE::SVT::FHeader). AABB는 [min, max)이고 page table AABB는
// voxel AABB를 16으로 나눈 것(최소는 내림·최대는 올림)을 해상도가 2의 거듭제곱이도록 늘린 것이다.
// 형식은 PixelFormat 번호다(저장 형식 — TexturePlatformData와 같다).
ROCKS_STRUCT()
struct SparseVolumeTextureHeader {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() IntVec3 virtualResolution;
    ROCKS_PROPERTY() IntVec3 virtualAabbMin;
    ROCKS_PROPERTY() IntVec3 virtualAabbMax;
    ROCKS_PROPERTY() IntVec3 pageTableResolution;
    ROCKS_PROPERTY() IntVec3 pageTableAabbMin;
    ROCKS_PROPERTY() IntVec3 pageTableAabbMax;
    ROCKS_PROPERTY() uint8 formatA = 0;
    ROCKS_PROPERTY() uint8 formatB = 0;
    ROCKS_PROPERTY() Vec4 fallbackA {};
    ROCKS_PROPERTY() Vec4 fallbackB {};
};

// 속성 index(0 = A, 1 = B)의 형식·fallback이다. 모르는 형식 번호는 Unknown이다.
ROCKS_TEXTURE_API graphics::PixelFormat
SparseVolumeAttributeFormat(const SparseVolumeTextureHeader& header, int32 attribute) noexcept;
ROCKS_TEXTURE_API const Vec4& SparseVolumeAttributeFallback(const SparseVolumeTextureHeader& header,
                                                            int32 attribute) noexcept;

// voxel AABB [aabbMin, aabbMax)와 형식·fallback으로 header를 만든다(UE FHeader 생성자).
ROCKS_TEXTURE_API SparseVolumeTextureHeader MakeSparseVolumeTextureHeader(
    const IntVec3& aabbMin, const IntVec3& aabbMax, graphics::PixelFormat formatA,
    graphics::PixelFormat formatB, const Vec4& fallbackA, const Vec4& fallbackB) noexcept;

// 애니메이션의 모든 프레임이 같은 mip 수 globalMipCount를 쓰도록 page table AABB를 다시 정한다(UE
// UpdatePageTableFromGlobalNumMipLevels): 최소를 2^(globalMipCount − 1) 배수로 내리고 해상도를 다시
// 2의 거듭제곱으로 올린다. globalMipCount는 1..31이어야 한다(아니면 InvalidArgument).
ROCKS_TEXTURE_API Result<void> AlignSparseVolumeTextureHeader(SparseVolumeTextureHeader& header,
                                                              int32 globalMipCount) noexcept;

// 형식이 SVT 형식이고 page table 각 축이 2048 이하·page table 크기(축 곱 × 4 byte)가 2 GiB 이하인지
// 본다(UE FHeader::Validate). 아니면 InvalidArgument다.
ROCKS_TEXTURE_API Result<void>
ValidateSparseVolumeTextureHeader(const SparseVolumeTextureHeader& header) noexcept;

// voxel AABB의 mip 수다(page table 해상도가 모든 축 1이 될 때까지 절반 — UE ComputeNumMipLevels).
ROCKS_TEXTURE_API int32 SparseVolumeTextureMipCount(const IntVec3& aabbMin,
                                                    const IntVec3& aabbMax) noexcept;

// mip 하나의 page 범위다(topology의 page 배열 안).
ROCKS_STRUCT()
struct SparseVolumeTextureMipPages {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 pageOffset = 0;
    ROCKS_PROPERTY() uint32 pageCount = 0;
};

// 데이터 있는 page 목록이다(UE FPageTopology). page는 맨 위 mip부터 mip 순서로 한 줄이고, page마다
// page table 좌표(PackSparseVolumePageCoord — mip page table 안 좌표)·tile index·부모 page
// index(root는 graphics::SparseVolumeNoParent)를 가진다. mips는 mip 0부터다.
ROCKS_STRUCT()
struct SparseVolumeTexturePageTopology {
    ROCKS_GENERATED_BODY()

    explicit SparseVolumeTexturePageTopology(Allocator& allocator) noexcept
        : mips(allocator), pageCoords(allocator), tileIndices(allocator), parentIndices(allocator) {
    }

    ROCKS_PROPERTY() Array<SparseVolumeTextureMipPages> mips;
    ROCKS_PROPERTY() Array<uint32> pageCoords;
    ROCKS_PROPERTY() Array<uint32> tileIndices;
    ROCKS_PROPERTY() Array<uint32> parentIndices;
};

// 압축 tile의 위치다(UE FTileStreamingMetaData). tile 하나는 | occupancy A | occupancy B | voxel A
// | voxel B | 순서이고, occupancy는 덧댄 voxel마다 1 bit(fallback과 다르면 1 — 183 word), voxel은
// bit가 1인 것만 차례로 담는다. tileDataOffsets는 N + 1개의 누적 offset(root tile 포함 전체
// 기준)이고 firstStreamingTile 앞의 tile(root)은 rootData에, 나머지는 streamable 바이트에 있다.
ROCKS_STRUCT()
struct SparseVolumeTextureTileStreaming {
    ROCKS_GENERATED_BODY()

    explicit SparseVolumeTextureTileStreaming(Allocator& allocator) noexcept
        : tileDataOffsets(allocator), voxelCountsA(allocator) {
    }

    ROCKS_PROPERTY() Array<uint32> tileDataOffsets;
    ROCKS_PROPERTY() Array<uint16> voxelCountsA;
    ROCKS_PROPERTY() uint32 firstStreamingTile = 0;
};

// tile 수다(voxelCountsA 길이).
inline uint32 SparseVolumeTileCount(const SparseVolumeTextureTileStreaming& streaming) noexcept {
    return uint32(streaming.voxelCountsA.Size());
}

// root tile 전체 byte 수다(root가 없으면 0).
ROCKS_TEXTURE_API uint32
SparseVolumeRootTileBytes(const SparseVolumeTextureTileStreaming& streaming) noexcept;

// tile의 구획이다(UE GetTileInfo). voxelBytesA·B는 속성 형식의 voxel byte(없으면 0)다. tile은 범위
// 안이어야 하고 streaming은 ValidateSparseVolumeTextureFrame을 통과한 것이어야 한다.
ROCKS_TEXTURE_API graphics::SparseVolumeTextureTileLayout
SparseVolumeTileLayoutOf(const SparseVolumeTextureTileStreaming& streaming, uint32 tile,
                         uint32 voxelBytesA, uint32 voxelBytesB) noexcept;

// SVT 한 프레임의 쿠킹 데이터다(UE FResources + 프레임 Transform). mipCount는 topology.mips 길이와
// 같다. rootData는 root tile(로드 때 상주), streamableMips는 나머지 tile의 bulk(크기
// streamableBytes)다. transform은 프레임 voxel 공간 → 볼륨 로컬 공간이다(UE 프레임 FTransform).
ROCKS_STRUCT()
struct SparseVolumeTextureFrameData {
    ROCKS_GENERATED_BODY()

    explicit SparseVolumeTextureFrameData(Allocator& allocator) noexcept
        : topology(allocator), streaming(allocator), rootData(allocator) {
    }

    ROCKS_PROPERTY() SparseVolumeTextureHeader header;
    ROCKS_PROPERTY() int32 mipCount = 0;
    ROCKS_PROPERTY() SparseVolumeTexturePageTopology topology;
    ROCKS_PROPERTY() SparseVolumeTextureTileStreaming streaming;
    ROCKS_PROPERTY() Array<uint8> rootData;
    ROCKS_PROPERTY() BulkDataRef streamableMips;
    ROCKS_PROPERTY() uint64 streamableBytes = 0;
    ROCKS_PROPERTY() Transform3d transform;
};

// 프레임 데이터의 일관성을 본다(48.7절 2): header 검증, mipCount = topology mip 수 ≥ 1, page 배열
// 셋의 길이가 같고 mip 범위가 위 mip부터 빈틈없이 이어짐, 맨 위 mip page ≤ 1이고 있으면 offset
// 0·tile 0, 부모가 바로 위 mip 범위 안(root는 SparseVolumeNoParent), tile index < tile 수,
// tileDataOffsets 길이 = tile 수 + 1·단조 증가·0부터, firstStreamingTile = 맨 위 mip page 수,
// rootData = root tile byte 수, streamableBytes = 나머지 byte 수, tile마다 occupancy 크기 + voxel A
// 크기 ≤ tile 크기이고 B가 있으면 남은 크기가 B voxel byte의 배수. 어긋나면 CorruptData, header
// 오류는 InvalidArgument다.
ROCKS_TEXTURE_API Result<void>
ValidateSparseVolumeTextureFrame(const SparseVolumeTextureFrameData& frame) noexcept;

} // namespace rocks
