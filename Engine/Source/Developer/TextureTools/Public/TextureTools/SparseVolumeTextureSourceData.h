#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <Texture/SparseVolumeTextureData.h>
#include <TextureTools/SparseVolumeTextureBuild.h>

// sparse volume texture 원본 프레임의 bulk 배치다(Docs/Design/Renderer 48.11절 4 —
// SparseVolumeTextureSourceFrame::bulk). 데이터가 있는 page의 16³ voxel만 담고 테두리는 담지 않는다
// (빌더가 채운다). 모두 little-endian이다:
//
//   | 판 u32 | page 수 n u32 | page table 선형 번호 u32 × n(오름차순) | A voxel | B voxel |
//
// 선형 번호는 프레임 AABB의 page table(MakeSparseVolumeTextureHeader)에서 x가 가장 빠른 순서다. 한
// 속성의 voxel은 page 순서로 이어지고 page 안에서는 x가 가장 빠르다. 형식이 없는 속성은 0 byte다.
namespace rocks {

inline constexpr uint32 SparseVolumeTextureSourceVersion = 1;
// page 하나의 voxel 수(16³)다.
inline constexpr usize SparseVolumePageVoxels = usize(graphics::SparseVolumeTileSize) *
                                                graphics::SparseVolumeTileSize *
                                                graphics::SparseVolumeTileSize;

// 프레임 하나의 voxel byte 상한이다. 압축 tile의 위치가 u32라서 쿠킹한 프레임도 이 크기까지다.
inline constexpr uint64 SparseVolumeTextureSourceMaxBytes = uint64{4} * 1024 * 1024 * 1024;

// voxel을 하나씩 받아 원본 bulk를 만든다. 큰 볼륨을 한 grid씩 읽어 쓸 때
// CreateSparseVolumeTextureSource(voxel을 두 번 방문한다) 대신 쓴다. 결과는 같은 voxel로 만든
// 원본을 EncodeSparseVolumeTextureSource에 준 것과 같다. 쓰는 순서는 결과를 바꾸지 않는다(같은
// 자리를 두 번 쓰지 않으면).
//
// 사용 예:
//   SparseVolumeTextureSourceWriter writer(allocator);
//   if (auto begun = writer.Begin(info); !begun) { return begun; }
//   if (auto wrote = writer.Write(IntVec3(3, 4, 5), 0, 0, density); !wrote) { return wrote; }
//   Array<uint8> bulk(allocator);
//   if (auto encoded = writer.Encode(bulk); !encoded) { return encoded; }
class ROCKS_TEXTURETOOLS_API SparseVolumeTextureSourceWriter {
public:
    // page의 voxel byte 합이 maxBytes를 넘으면 쓰기가 CapacityExceeded로 끝난다(멀리 흩어진 voxel은
    // 하나마다 page를 만들어 작은 파일도 메모리를 크게 쓴다).
    explicit SparseVolumeTextureSourceWriter(
        Allocator& allocator, uint64 maxBytes = SparseVolumeTextureSourceMaxBytes) noexcept;

    // 앞 내용을 지우고 빈 볼륨으로 시작한다. 오류는 CreateSparseVolumeTextureSource의 입력 검사와
    // 같다.
    Result<void> Begin(const SparseVolumeTextureCreateInfo& info) noexcept;

    // voxel 하나의 한 성분을 쓴다. fallback과 같은 값은 page를 만들지 않는다. 오류: AABB 밖이거나
    // attribute(0·1)·component(0–3)가 범위 밖이거나 없는 속성 InvalidArgument, byte 상한을 넘음
    // CapacityExceeded, 할당 실패.
    Result<void> Write(const IntVec3& coord, int32 attribute, int32 component,
                       float value) noexcept;

    // 상자 [minimum, maximum) 안의 모든 voxel에 같은 값을 쓴다. 빈 상자는 아무 일도 하지 않는다.
    // 오류는 Write와 같다.
    Result<void> Fill(const IntVec3& minimum, const IntVec3& maximum, int32 attribute,
                      int32 component, float value) noexcept;

    // 원본 bulk를 out에 쓴다(앞 내용은 지운다). 오류: 할당 실패.
    Result<void> Encode(Array<uint8>& out) const noexcept;

    // 만든 page 수다.
    uint32 PageCount() const noexcept {
        return pageCount_;
    }

private:
    // page를 이만큼씩 모아 잡는다(커져도 앞 page를 옮기지 않는다).
    static constexpr usize PagesPerChunk = 64;

    bool Accepts(int32 attribute, int32 component) const noexcept;
    float FallbackOf(int32 attribute, int32 component) const noexcept;
    // page table 항목(0 = 없음, n = page n − 1)에 page가 없으면 fallback으로 채운 page를 만든다.
    Result<void> RequirePage(uint32& entry) noexcept;
    uint8* PageVoxels(uint32 page, int32 attribute) noexcept;

    Allocator* allocator_;
    uint64 maxBytes_;
    SparseVolumeTextureHeader header_;
    graphics::PixelFormat formats_[graphics::SparseVolumeAttributeCount] = {};
    uint32 voxelBytes_[graphics::SparseVolumeAttributeCount] = {};
    Array<uint32> pageTable_;
    Array<Array<uint8>> chunks_[graphics::SparseVolumeAttributeCount];
    uint32 pageCount_ = 0;
};

// 원본(mip 0만 쓴다)을 bulk 배치로 바꾼다. 오류: mip이 없는 원본 InvalidArgument, 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void>
EncodeSparseVolumeTextureSource(const SparseVolumeTextureSource& source,
                                Array<uint8>& out) noexcept;

// bulk를 빌더가 받는 원본(mip 0만 있는)으로 푼다. info는 그 프레임의 AABB와 에셋의 형식·
// fallback이다. 오류: 판이 다르거나 크기가 맞지 않거나 page 번호가 오름차순이 아니거나 page가 AABB
// 밖이면 CorruptData, info가 CreateSparseVolumeTextureSource의 조건을 어기면 InvalidArgument, 할당
// 실패. 실패하면 out은 비어 있다.
//
// 사용 예(쿠킹):
//   SparseVolumeTextureSource source(allocator);
//   if (auto decoded = DecodeSparseVolumeTextureSource(info, bulk, source); !decoded) { ... }
//   BuildSparseVolumeTextureFrame(source, addressing, mipCount, frame, streamable);
ROCKS_TEXTURETOOLS_API Result<void>
DecodeSparseVolumeTextureSource(const SparseVolumeTextureCreateInfo& info, Span<const uint8> bytes,
                                SparseVolumeTextureSource& out) noexcept;

} // namespace rocks
