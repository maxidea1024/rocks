#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/SparseVolumeTextureFormat.h>
#include <RenderData/RenderSparseVolumeTextureDesc.h>

namespace sandbox {

// 시험용 sparse volume texture 하나의 모양이다.
struct SparseVolumeTestShape {
    const char* label = "";
    rocks::graphics::PixelFormat formatA = rocks::graphics::PixelFormat::Unknown;
    rocks::graphics::PixelFormat formatB = rocks::graphics::PixelFormat::Unknown;
    rocks::Vec4 fallbackA{};
    rocks::Vec4 fallbackB{};
    // 볼륨 전체의 voxel 해상도와, 프레임 page table이 시작하는 page다.
    rocks::IntVec3 resolution;
    rocks::IntVec3 pageOffset;
    // 축마다의 주소 방식(Clamp 0·Wrap 1·Mirror 2)이다. tile 테두리도 이 방식으로 채운다.
    rocks::uint32 addressModes[3] = {0, 0, 0};
};

// 무늬 볼륨과 그 CPU 참조다. mip마다 서로 다른 무늬를 직접 써서(위 mip이 아래 mip의 평균이 아니다)
// mip을 잘못 고른 표본도 드러난다. 쿠킹 빌더는 editor data 없는 Game 타깃에 링크되지 않으므로
// 프레임 배열을 여기서 만든다. 빌더 자체는 TextureTools 단위 시험이 확인한다.
class SparseVolumeTestVolume {
public:
    static constexpr rocks::int32 MipCount = 3;
    static constexpr rocks::int32 RootMip = MipCount - 1;
    // mip 0 page table의 한 변이다(root page 하나가 되는 2의 거듭제곱).
    static constexpr rocks::int32 PageSide = 1 << RootMip;

    explicit SparseVolumeTestVolume(rocks::Allocator& allocator) noexcept;

    // 할당에 실패하면 거짓이다.
    bool Build(const SparseVolumeTestShape& shape) noexcept;

    const SparseVolumeTestShape& Shape() const noexcept {
        return shape_;
    }

    // 이 객체의 배열을 빌린 desc다. RootOnly면 streamSource는 부르는 쪽이 채운다.
    rocks::render::RenderSparseVolumeTextureDesc
    Desc(rocks::render::RenderSparseVolumeTextureResidency residency) const noexcept;
    rocks::Span<const rocks::uint8> Streamable() const noexcept {
        return streamable_.View();
    }

    // mip page table 좌표의 tile 번호다. page가 없으면 −1이다.
    rocks::int32 TileAt(rocks::int32 mip, const rocks::IntVec3& page) const noexcept;
    // tile의 덧댄 18³ voxel 바이트다(속성 형식 그대로). 속성이 없으면 비어 있다.
    rocks::Span<const rocks::uint8> TileBytes(rocks::int32 tile,
                                              rocks::int32 attribute) const noexcept;
    rocks::int32 TileCount() const noexcept {
        return static_cast<rocks::int32>(voxelCountsA_.Size());
    }

    // mip의 볼륨 해상도다.
    rocks::IntVec3 MipResolution(rocks::int32 mip) const noexcept;
    // 주소 방식을 적용한 voxel 값이다(page가 없으면 fallback).
    rocks::Vec4 Load(const rocks::IntVec3& coord, rocks::int32 mip,
                     rocks::int32 attribute) const noexcept;
    // 볼륨 uvw를 mip에서 표본한 값이다. residentMip은 상주한 tile의 mip(AllMips면 mip, RootOnly면
    // RootMip)이고, page가 mip에 없으면 fallback이다.
    rocks::Vec4 Sample(const rocks::Vec3d& uvw, rocks::int32 mip, rocks::int32 residentMip,
                       rocks::int32 attribute) const noexcept;

private:
    rocks::graphics::PixelFormat Format(rocks::int32 attribute) const noexcept;
    rocks::IntVec3 Address(const rocks::IntVec3& coord, rocks::int32 mip) const noexcept;
    bool PagePresent(rocks::int32 mip, const rocks::IntVec3& page) const noexcept;
    void WriteVoxel(rocks::uint8* bytes, rocks::int64 index, const rocks::IntVec3& coord,
                    rocks::int32 mip, rocks::int32 attribute) const noexcept;
    rocks::Vec4 Filter(rocks::int32 tile, const rocks::Vec3d& position,
                       rocks::int32 attribute) const noexcept;

    SparseVolumeTestShape shape_;
    rocks::int32 tileOfPage_[MipCount][PageSide * PageSide * PageSide] = {};
    rocks::render::RenderSparseVolumeMipPages mips_[MipCount];
    rocks::Array<rocks::uint32> pageCoords_;
    rocks::Array<rocks::uint32> tileIndices_;
    rocks::Array<rocks::uint32> parentIndices_;
    rocks::Array<rocks::uint32> tileDataOffsets_;
    rocks::Array<rocks::uint16> voxelCountsA_;
    rocks::Array<rocks::uint8> root_;
    rocks::Array<rocks::uint8> streamable_;
    rocks::Array<rocks::uint8> tiles_[rocks::graphics::SparseVolumeAttributeCount];
    // 모든 tile 바이트를 넘기는 프레임과, root만 넘기는 프레임이다.
    rocks::render::RenderSparseVolumeTextureFrameDesc allMipsFrame_;
    rocks::render::RenderSparseVolumeTextureFrameDesc rootOnlyFrame_;
};

} // namespace sandbox
