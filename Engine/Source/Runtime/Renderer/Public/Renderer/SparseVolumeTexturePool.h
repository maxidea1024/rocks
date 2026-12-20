#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>

// sparse volume texture GPU 자원의 CPU 계획이다(Docs/Design/Renderer 48.8절 5–7·9, UE 5.8
// SparseVolumeTextureStreamingManager.cpp:618–835·1680–1825,
// SparseVolumeTextureTileDataTexture.cpp, SparseVolumeTexture.cpp:870). tile 풀 용량·해상도, slot
// 좌표, page table 갱신 목록, 올리기 묶음과 packed uniform을 장치 없이 계산한다(시험 가능). 렌더러
// GPU 쪽(RendererGpu)이 이 결과로 텍스처를 만들고 올리기·page table CS를 기록한다.
//
// 사용 예:
//   const uint32 capacity = SparseVolumeTileCapacity(rootTiles, maxFrameTiles, frames, 3.0f);
//   const SparseVolumeTileTextureSize size = SparseVolumeTileTextureResolution(capacity, 2);
//   Array<SparseVolumePageTableUpdate> updates(allocator);
//   (void)BuildSparseVolumePageTableUpdates(frameView, residentTiles, tileEntries,
//                                           residentPages, updates);
namespace rocks::render {

// 3D 텍스처 한 축의 상한이다(UE SVT::MaxVolumeTextureDim).
inline constexpr int32 SparseVolumeMaxTextureDim = 2048;
// tile 텍스처 한 축의 tile 수 상한이다(2048 ÷ 18).
inline constexpr int32 SparseVolumeMaxTilesPerAxis =
    SparseVolumeMaxTextureDim / graphics::SparseVolumeTilePaddedSize;
// page table 항목의 mip bit 위치다(항목 = tile 좌표 8|8|8 | mip << 24, 0 = null tile).
inline constexpr uint32 SparseVolumePageEntryMipShift = 24;

// tile 풀의 tile 수다(UE :707–708): max(1, rootTiles + ⌈f × maxFrameTiles⌉), f는 프레임이 하나
// 이하면 1, 아니면 clamp(poolSizeFactor, 1, frameCount)다(유한하지 않으면 1).
ROCKS_RENDERER_API uint32 SparseVolumeTileCapacity(uint32 rootTiles, uint32 maxFrameTiles,
                                                   uint32 frameCount,
                                                   float poolSizeFactor) noexcept;

// tile 텍스처 크기(tile 단위)다. clamped는 한도 때문에 capacity보다 작게 줄였는가다.
struct SparseVolumeTileTextureSize {
    IntVec3 tiles{1, 1, 1};
    bool clamped = false;

    uint32 Capacity() const noexcept {
        return uint32(tiles.x) * uint32(tiles.y) * uint32(tiles.z);
    }
};

// capacity 이상을 담는 tile 텍스처 크기다(UE GetVolumeResolutionInTiles — 가장 작은 정육면체에서
// Z·Y·X 순으로 줄임). 축 × 18 > 2048이거나 크기 × maxVoxelBytes > 2 GiB면 UE
// GetLargestPossibleVolumeResolutionInTiles 값으로 줄이고 clamped다. maxVoxelBytes는 두 속성 voxel
// byte 중 큰 것(≥ 1)이다.
ROCKS_RENDERER_API SparseVolumeTileTextureSize
SparseVolumeTileTextureResolution(uint32 capacity, uint32 maxVoxelBytes) noexcept;

// slot 번호(x가 가장 빠름)의 tile 좌표다. slot < tiles 곱이어야 한다.
ROCKS_RENDERER_API IntVec3 SparseVolumeTileSlotCoord(uint32 slot, const IntVec3& tiles) noexcept;

// tile 텍스처 형식이다(48.8절 4): 속성 형식과 같고 BGRA8Unorm만 RGBA8Unorm이다(Unknown은 Unknown).
ROCKS_RENDERER_API graphics::PixelFormat
SparseVolumeTileTextureFormat(graphics::PixelFormat attributeFormat) noexcept;

// page table 갱신 하나다(UE PageTableUpdater 항목). coord는 그 mip page table 좌표(11|11|10)다.
struct SparseVolumePageTableUpdate {
    uint32 mip = 0;
    uint32 coord = 0;
    uint32 entry = 0;
};

// 상주가 바뀐 page의 page table 항목을 만든다(UE :1680–1825).
// - residentTiles: tile마다 상주 여부(0·1), tileEntries: tile마다 slot 좌표(8|8|8 — 상주 tile만
//   뜻이 있다). 길이는 tile 수(frame.voxelCountsA 길이)다.
// - residentPages: page마다 앞 갱신의 상주 여부(0·1 — 길이 page 수, 처음엔 0). 새 값으로 바뀐다.
// - 새 상주 = (부모 없음 또는 부모 상주) 그리고 tile 상주. 갱신 대상 = 상주가 바뀐 page와, 상주가
//   아니면서 조상 중 바뀐 것이 있는 page다. 항목은 상주면 자기 slot | 자기 mip << 24, 아니면
//   가장 가까운 상주 조상 slot | 그 mip << 24다(상주 조상이 없으면 0 — root가 없는 프레임).
// - out은 비우고 위 mip부터 page 순으로 채운다.
// frame은 ValidateSparseVolumeTextureFrameLayout을 통과한 것이어야 한다. 오류: 배열 길이가 다르면
// InvalidArgument, 할당 실패.
ROCKS_RENDERER_API Result<void>
BuildSparseVolumePageTableUpdates(const graphics::SparseVolumeTextureFrameView& frame,
                                  Span<const uint8> residentTiles, Span<const uint32> tileEntries,
                                  Array<uint8>& residentPages,
                                  Array<SparseVolumePageTableUpdate>& out) noexcept;

// tile 올리기 묶음이다(48.8절 7 — UE FTileUploader). tile마다 대상 slot 좌표와, 있는 속성마다
// occupancy word(tile당 183)·tile 데이터 시작 voxel index·voxel 바이트(속성 형식 그대로)를 쌓는다.
// Finish가 occupancy 끝에 0 word 하나를 붙이고 voxel 바이트를 4 byte로 채운다(raw 버퍼).
//
// 사용 예:
//   SparseVolumeTileUploadBatch batch(allocator);
//   batch.Reset(formatA, formatB);
//   (void)batch.AddNullTile(0);
//   (void)batch.AddTile(rootSlot, frameView, rootData, {}, 0);
//   (void)batch.Finish();
class ROCKS_RENDERER_API SparseVolumeTileUploadBatch {
public:
    explicit SparseVolumeTileUploadBatch(Allocator& allocator) noexcept;

    // 비우고 속성 형식을 정한다(SVT 형식 — Unknown은 그 속성 없음).
    void Reset(graphics::PixelFormat formatA, graphics::PixelFormat formatB) noexcept;

    // occupancy 0·voxel 0개 tile(null tile — 모든 voxel이 fallback)을 더한다.
    Result<void> AddNullTile(uint32 slotCoord) noexcept;

    // 프레임 tile 하나를 더한다. root tile(tile < firstStreamingTile)은 root, 그 밖은 streamable
    // 바이트에서 읽는다. 오류: tile 범위 밖 InvalidArgument, 바이트가 모자라면 CorruptData, voxel
    // 수가 uint32를 넘으면 CapacityExceeded, 할당 실패.
    Result<void> AddTile(uint32 slotCoord, const graphics::SparseVolumeTextureFrameView& frame,
                         Span<const uint8> root, Span<const uint8> streamable,
                         uint32 tile) noexcept;

    // AddTile과 같되 바이트를 bytes에서 읽는다. bytes는 tile layout offset 기준 bytesOffset부터의
    // 바이트다(root tile은 root, 그 밖은 streamable 기준 — 스트리밍 읽기 버퍼 하나가 연속 tile
    // 범위를 담는다, 48.9절 7). 오류는 AddTile과 같다(범위 밖 바이트는 CorruptData).
    Result<void> AddTileAt(uint32 slotCoord, const graphics::SparseVolumeTextureFrameView& frame,
                           uint32 tile, Span<const uint8> bytes, uint64 bytesOffset) noexcept;

    // 끝 0 word와 4 byte 채움을 붙인다(한 번). 오류: 할당 실패.
    Result<void> Finish() noexcept;

    uint32 TileCount() const noexcept {
        return uint32(dstCoords_.Size());
    }

    graphics::PixelFormat Format(int32 attribute) const noexcept {
        return formats_[attribute];
    }

    Span<const uint32> DstCoords() const noexcept {
        return dstCoords_.View();
    }

    Span<const uint32> Occupancy(int32 attribute) const noexcept {
        return occupancy_[attribute].View();
    }

    Span<const uint32> VoxelStarts(int32 attribute) const noexcept {
        return voxelStarts_[attribute].View();
    }

    Span<const uint8> Voxels(int32 attribute) const noexcept {
        return voxels_[attribute].View();
    }

private:
    graphics::PixelFormat formats_[graphics::SparseVolumeAttributeCount] = {};
    uint32 voxelCounts_[graphics::SparseVolumeAttributeCount] = {};
    Array<uint32> dstCoords_;
    Array<uint32> occupancy_[graphics::SparseVolumeAttributeCount];
    Array<uint32> voxelStarts_[graphics::SparseVolumeAttributeCount];
    Array<uint8> voxels_[graphics::SparseVolumeAttributeCount];
    bool finished_ = false;
};

// 머티리얼·소비자 셰이더의 packed uniform 둘이다(UE FTextureRenderResources::GetPackedUniforms).
// packed0 = (page 해상도 xyz = volumeResolution ÷ 16의 float bit, page table offset 11|11|10),
// packed1 = (tile texel 크기 xyz = 1 ÷ tile 텍스처 voxel 해상도의 float bit, 프레임 index(16) |
// (mip 수 − 1) << 16)이다.
struct SparseVolumeTexturePackedUniforms {
    uint32 packed0[4] = {};
    uint32 packed1[4] = {};
};

ROCKS_RENDERER_API SparseVolumeTexturePackedUniforms MakeSparseVolumeTexturePackedUniforms(
    const IntVec3& volumeResolution, const IntVec3& pageTableAabbMin,
    const IntVec3& tileTextureVoxels, uint32 frameIndex, uint32 mipCount) noexcept;

} // namespace rocks::render
