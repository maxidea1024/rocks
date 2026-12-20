#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>

// sparse volume texture(SVT)의 형식 지식이다(Docs/Design/Renderer 48.7절 1·48.8절 1, UE 5.8
// SparseVolumeTextureUtility·SparseVolumeTexture.h의 FTileStreamingMetaData·GetTileInfo). 쿠킹
// 데이터(Texture 모듈)·빌더(TextureTools)·GPU 올리기(Renderer)가 같이 쓴다. 볼륨은 16³ voxel
// tile(page)로 나뉘고 tile은 둘레 1 voxel 테두리를 덧대 18³으로 저장한다. 속성은 둘(A·B)이다.
//
// 압축 tile 하나는 | occupancy A | occupancy B | voxel A | voxel B | 순서다. occupancy는 덧댄
// voxel마다 1 bit(fallback과 다르면 1 — 183 word)이고 voxel은 bit가 1인 것만 차례로 담는다.
// tileDataOffsets는 N + 1개의 누적 offset(root tile 포함 전체 기준)이고 firstStreamingTile 앞의
// tile(root)은 root 바이트에, 나머지는 streamable 바이트에 있다.
//
// 사용 예:
//   const uint32 bytesA = SparseVolumeVoxelBytes(PixelFormat::R16Float);       // 2
//   const SparseVolumeTextureTileLayout layout = SparseVolumeTileLayoutOf(
//       tileDataOffsets, voxelCountsA, firstStreamingTile, tile, bytesA, 0);
//   const uint8* occupancy = rootOrStreamable + layout.offset + layout.occupancyOffsets[0];
namespace rocks::graphics {

inline constexpr int32 SparseVolumeTileSize = 16;
inline constexpr int32 SparseVolumeTileBorder = 1;
inline constexpr int32 SparseVolumeTilePaddedSize =
    SparseVolumeTileSize + 2 * SparseVolumeTileBorder;
inline constexpr int32 SparseVolumeVoxelsPerPaddedTile =
    SparseVolumeTilePaddedSize * SparseVolumeTilePaddedSize * SparseVolumeTilePaddedSize;
inline constexpr int32 SparseVolumeOccupancyWordsPerPaddedTile =
    (SparseVolumeVoxelsPerPaddedTile + 31) / 32;
inline constexpr uint32 SparseVolumeOccupancyBytesPerPaddedTile =
    uint32(SparseVolumeOccupancyWordsPerPaddedTile) * 4u;
// 장치와 무관하게 정한 page table·3D 텍스처 한 축의 상한과 GPU 자원 하나의 상한이다(UE 값).
inline constexpr int32 SparseVolumeMaxPageTableDim = 2048;
inline constexpr int64 SparseVolumeMaxResourceBytes = 2048LL * 1024LL * 1024LL;
// page table 축이 2048 이하이므로 mip은 최대 12개다.
inline constexpr int32 SparseVolumeMaxMipCount = 12;
// 속성 수(A·B)와 root page의 부모 index다.
inline constexpr int32 SparseVolumeAttributeCount = 2;
inline constexpr uint32 SparseVolumeNoParent = NumericLimits<uint32>::Max();

// SVT 속성 형식인지다. Unknown(속성 없음)과 R8Unorm·RG8Unorm·RGBA8Unorm·BGRA8Unorm·R16Float·
// RG16Float·RGBA16Float·R32Float·RG32Float·RGBA32Float·RGB10A2Unorm·RG11B10Ufloat만 참이다(UE
// IsSupportedFormat — 대응은 48.7절 1).
ROCKS_GRAPHICSTYPES_API bool IsSparseVolumeTextureFormat(PixelFormat format) noexcept;

// voxel 하나의 byte 수다(Unknown과 SVT 형식이 아닌 것은 0).
ROCKS_GRAPHICSTYPES_API uint32 SparseVolumeVoxelBytes(PixelFormat format) noexcept;

// voxel 배열 bytes의 index번째 voxel을 읽는다. 없는 성분은 0이다(UE ReadVoxel). format은 SVT
// 형식이어야 하고(아니면 0), bytes는 (index + 1)·SparseVolumeVoxelBytes 이상이어야 한다.
ROCKS_GRAPHICSTYPES_API Vec4 ReadSparseVolumeVoxel(const uint8* bytes, int64 index,
                                                   PixelFormat format) noexcept;

// index번째 voxel에 value를 쓴다. component가 −1이면 모든 성분, 0..3이면 그 성분만 쓴다. 양자화는
// UE WriteVoxel과 같다(unorm은 [0, 1]로 자른 뒤 최대값을 곱해 버림, half는 Float16::FromFloat).
// 묶음 형식(RGB10A2Unorm·RG11B10Ufloat)은 그 성분 bit를 먼저 지운다(UE는 OR만 한다 — 48.7절 1
// 정정).
ROCKS_GRAPHICSTYPES_API void WriteSparseVolumeVoxel(uint8* bytes, int64 index, PixelFormat format,
                                                    const Vec4& value,
                                                    int32 component = -1) noexcept;

// value를 format으로 썼다 읽은 값이다(양자화 fallback — 빈 voxel 값).
ROCKS_GRAPHICSTYPES_API Vec4 QuantizeSparseVolumeVoxel(PixelFormat format,
                                                       const Vec4& value) noexcept;

// page table 좌표를 x 11·y 11·z 10 bit로 묶는다(넘치는 bit는 버린다 — UE PackX11Y11Z10).
constexpr uint32 PackSparseVolumePageCoord(const IntVec3& coord) noexcept {
    return (uint32(coord.x) & 0x7FFu) | ((uint32(coord.y) & 0x7FFu) << 11u) |
           ((uint32(coord.z) & 0x3FFu) << 22u);
}

constexpr IntVec3 UnpackSparseVolumePageCoord(uint32 packed) noexcept {
    return IntVec3(int32(packed & 0x7FFu), int32((packed >> 11u) & 0x7FFu),
                   int32((packed >> 22u) & 0x3FFu));
}

// 물리 tile 좌표(tile 단위)를 축마다 8 bit로 묶는다(UE PackPageTableEntry — 위 8 bit는 page table이
// tile의 mip을 둔다).
constexpr uint32 PackSparseVolumeTileCoord(const IntVec3& coord) noexcept {
    return (uint32(coord.x) & 0xFFu) | ((uint32(coord.y) & 0xFFu) << 8u) |
           ((uint32(coord.z) & 0xFFu) << 16u);
}

constexpr IntVec3 UnpackSparseVolumeTileCoord(uint32 packed) noexcept {
    return IntVec3(int32(packed & 0xFFu), int32((packed >> 8u) & 0xFFu),
                   int32((packed >> 16u) & 0xFFu));
}

// 압축 tile 하나의 구획이다(UE FTileInfo). offset은 root 바이트(root tile) 또는 streamable
// 바이트(그 밖) 안의 시작이고, 나머지 offset은 tile 시작 기준이다.
struct SparseVolumeTextureTileLayout {
    uint32 offset = 0;
    uint32 size = 0;
    uint32 occupancyOffsets[SparseVolumeAttributeCount] = {};
    uint32 occupancySizes[SparseVolumeAttributeCount] = {};
    uint32 voxelOffsets[SparseVolumeAttributeCount] = {};
    uint32 voxelSizes[SparseVolumeAttributeCount] = {};
    uint32 voxelCounts[SparseVolumeAttributeCount] = {};
};

// root tile 전체 byte 수다(tile이 없으면 0).
ROCKS_GRAPHICSTYPES_API uint32 SparseVolumeRootTileBytes(Span<const uint32> tileDataOffsets,
                                                         uint32 firstStreamingTile) noexcept;

// tile의 구획이다(UE GetTileInfo). voxelBytesA·B는 속성 형식의 voxel byte(없으면 0)다. tile은 범위
// 안이어야 하고 배열은 ValidateSparseVolumeTextureFrameLayout을 통과한 것이어야 한다.
ROCKS_GRAPHICSTYPES_API SparseVolumeTextureTileLayout SparseVolumeTileLayoutOf(
    Span<const uint32> tileDataOffsets, Span<const uint16> voxelCountsA, uint32 firstStreamingTile,
    uint32 tile, uint32 voxelBytesA, uint32 voxelBytesB) noexcept;

// 한 프레임의 page·tile 배열을 빌려 보는 view다(쿠킹 데이터와 렌더러 desc가 같은 검사를 쓴다).
// mipPageOffsets·mipPageCounts는 mip 0부터 mip 수만큼이다.
struct SparseVolumeTextureFrameView {
    PixelFormat formatA = PixelFormat::Unknown;
    PixelFormat formatB = PixelFormat::Unknown;
    IntVec3 pageTableResolution;
    Span<const uint32> mipPageOffsets;
    Span<const uint32> mipPageCounts;
    Span<const uint32> pageCoords;
    Span<const uint32> tileIndices;
    Span<const uint32> parentIndices;
    Span<const uint32> tileDataOffsets;
    Span<const uint16> voxelCountsA;
    uint32 firstStreamingTile = 0;
    uint64 rootBytes = 0;
    uint64 streamableBytes = 0;
};

// 프레임 배열의 일관성을 본다(48.7절 2·48.8절 3). 형식이 SVT 형식이고 둘 다 Unknown은 아니며 page
// table 축이 1..2048이 아니면 InvalidArgument다. 그 밖에 아래가 어긋나면 CorruptData다: mip 수
// 1..12이고 두 mip 배열 길이가 같음, page 배열 셋의 길이가 같고 mip 범위가 위 mip부터 빈틈없이
// 이어짐, 맨 위 mip page ≤ 1이고 있으면 offset 0·tile 0, page 좌표가 그 mip page table(max(1,
// 해상도 >> mip)) 안, 부모가 바로 위 mip 범위 안(root는 SparseVolumeNoParent), tile index < tile
// 수(voxelCountsA 길이), tileDataOffsets 길이 = tile 수 + 1·0부터 단조 증가, firstStreamingTile =
// 맨 위 mip page 수, rootBytes = root tile byte 수, streamableBytes = 나머지 byte 수, tile마다
// occupancy + voxel A 크기 ≤ tile 크기이고 남은 크기가 B voxel byte의 배수(B가 없으면 0).
ROCKS_GRAPHICSTYPES_API Result<void>
ValidateSparseVolumeTextureFrameLayout(const SparseVolumeTextureFrameView& frame) noexcept;

} // namespace rocks::graphics
