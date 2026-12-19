#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Texture/SparseVolumeTextureData.h>
#include <Texture/TextureEnums.h>

// sparse volume texture 빌더다(Docs/Design/Renderer 48.7절 4, UE 5.8 UE::SVT::FTextureData·
// FDerivedTextureData·FResources::Build·CompressTiles). voxel 입력(방문자 또는 dense 배열)으로 mip
// 0 원본을 만들고, 원본에서 프레임 쿠킹 데이터(테두리·mip·같은 tile 합침·page topology·tile 압축)를
// 만든다. 순수 함수이고 같은 입력이면 같은 byte다(page 할당은 page table 선형 순서).
//
// 사용 예:
//   SparseVolumeTextureCreateInfo info;
//   info.aabbMax = IntVec3(64, 64, 64);
//   info.formatA = graphics::PixelFormat::R16Float;
//   SparseVolumeTextureSource source(allocator);
//   if (!CreateSparseVolumeTextureSourceFromDense(info, densityBytes, {}, source)) { ... }
//   SparseVolumeTextureAddressing addressing;
//   addressing.volumeResolution = IntVec3(64, 64, 64);
//   SparseVolumeTextureFrameData frame(allocator);
//   Array<uint8> streamable(allocator);
//   if (!BuildSparseVolumeTextureFrame(source, addressing, SparseVolumeTextureMipCount(
//           info.aabbMin, info.aabbMax), frame, streamable)) { ... }
namespace rocks {

// voxel 입력의 범위·형식이다(UE FTextureDataCreateInfo). AABB는 [aabbMin, aabbMax)이고 모든 축에서
// aabbMin ≥ 0, aabbMin < aabbMax여야 한다. 형식은 SVT 형식(IsSparseVolumeTextureFormat)이고 둘 중
// 하나는 Unknown이 아니어야 한다.
struct SparseVolumeTextureCreateInfo {
    IntVec3 aabbMin;
    IntVec3 aabbMax;
    graphics::PixelFormat formatA = graphics::PixelFormat::Unknown;
    graphics::PixelFormat formatB = graphics::PixelFormat::Unknown;
    Vec4 fallbackA{};
    Vec4 fallbackB{};
};

// 주소 방식이다(UE FTextureDataAddressingInfo). volumeResolution은 모든 프레임 AABB 합집합의
// 해상도이고 주소 방식은 mip마다 max(1, 해상도 >> mip)에 적용한다. Border는 받지 않는다.
struct SparseVolumeTextureAddressing {
    IntVec3 volumeResolution;
    TextureAddress addressX = TextureAddress::Wrap;
    TextureAddress addressY = TextureAddress::Wrap;
    TextureAddress addressZ = TextureAddress::Wrap;
};

// voxel 방문을 받는 쪽이다(UE ITextureDataProvider 콜백). coord는 voxel AABB 안 절대 좌표,
// attribute는 0(A)·1(B), component는 0..3이다.
class SparseVolumeTextureVoxelVisitor {
public:
    virtual void OnVoxel(const IntVec3& coord, int32 attribute, int32 component,
                         float value) noexcept = 0;

protected:
    ~SparseVolumeTextureVoxelVisitor() = default;
};

// voxel 입력이다(UE ITextureDataProvider). Visit은 같은 voxel들을 매번 같은 순서로 방문해야
// 한다(빌더가 두 번 부른다 — page 표시, 값 쓰기). 방문하지 않은 voxel은 fallback이다.
class SparseVolumeTextureVoxelProvider {
public:
    virtual ~SparseVolumeTextureVoxelProvider() = default;

    virtual SparseVolumeTextureCreateInfo CreateInfo() const noexcept = 0;
    virtual void Visit(SparseVolumeTextureVoxelVisitor& visitor) const noexcept = 0;
};

// 원본 mip 하나다(UE FTextureData::FMipMap). pageTable은 mip page table 해상도의 dense 배열(x가
// 가장 빠름, 0 = 데이터 없음, n = tile n − 1)이고 tileData는 속성마다 덧댄 18³ tile을 이은
// 바이트다.
struct SparseVolumeTextureSourceMip {
    explicit SparseVolumeTextureSourceMip(Allocator& allocator) noexcept
        : pageTable(allocator), tileData{Array<uint8>(allocator), Array<uint8>(allocator)} {
    }

    Array<uint32> pageTable;
    Array<uint8> tileData[graphics::SparseVolumeAttributeCount];
    uint32 tileCount = 0;
};

// 빌드 전 원본이다(UE FTextureData). quantizedFallback은 fallback을 형식으로 썼다 읽은 값이다.
struct SparseVolumeTextureSource {
    explicit SparseVolumeTextureSource(Allocator& allocator) noexcept : mips(allocator) {
    }

    SparseVolumeTextureHeader header;
    Vec4 quantizedFallback[graphics::SparseVolumeAttributeCount] = {};
    Array<SparseVolumeTextureSourceMip> mips;
};

// provider로 mip 0 원본을 만든다(UE FTextureData::Create): 값이 fallback 성분과 다른 voxel이 있는
// page를 할당하고(page table 선형 순서로 번호), tile을 양자화 fallback으로 채운 뒤 방문 값을 쓴다.
//
// 오류: CreateInfo가 위 조건을 어기거나 header 검증(ValidateSparseVolumeTextureHeader)을 못 지나면,
// 방문 좌표가 AABB 밖이거나 attribute·component가 범위 밖이면 InvalidArgument, 할당 실패는 그
// 오류다. 실패하면 out은 비어 있다.
ROCKS_TEXTURETOOLS_API Result<void>
CreateSparseVolumeTextureSource(const SparseVolumeTextureVoxelProvider& provider,
                                SparseVolumeTextureSource& out) noexcept;

// dense 배열로 mip 0 원본을 만든다(UE CreateFromDense). a·b는 AABB 크기의 voxel 배열(x가 가장 빠름,
// 형식 바이트 — 속성이 Unknown이면 빈 배열)이다. fallback과 바이트가 다른 voxel이 있는 page를
// 할당한다. UE는 aabbMin이 16의 배수가 아니면 행 시작을 잘못 잡는다 — 여기서는 voxel마다 자기
// page에 쓴다.
//
// 오류: CreateSparseVolumeTextureSource와 같고, 배열 크기가 맞지 않으면 InvalidArgument다.
ROCKS_TEXTURETOOLS_API Result<void>
CreateSparseVolumeTextureSourceFromDense(const SparseVolumeTextureCreateInfo& info,
                                         Span<const uint8> a, Span<const uint8> b,
                                         SparseVolumeTextureSource& out) noexcept;

// 원본의 voxel 하나를 읽는다(UE FTextureData::Load): coord에 주소 방식을 mip 해상도로 적용하고,
// page가 없거나 범위 밖이면 양자화 fallback이다.
ROCKS_TEXTURETOOLS_API Vec4 LoadSparseVolumeTextureVoxel(
    const SparseVolumeTextureSource& source, const IntVec3& coord, int32 mip, int32 attribute,
    const SparseVolumeTextureAddressing& addressing) noexcept;

// 원본(mip 0만 있는)으로 프레임 쿠킹 데이터를 만든다(UE BuildDerivedData + FResources::Build): page
// AABB를 globalMipCount에 맞추고, mip 0 테두리, 위 mip(아래 2×2×2 page 중 데이터 있는 것이 있으면
// 할당, voxel은 아래 mip 8개 평균, 테두리), 위 mip부터 page를 한 줄로(같은 tile 바이트는 하나),
// topology, tile 압축을 거친다. out.streamableMips는 비우고(쿠킹이 streamable을 bulk로 기록한다)
// streamableBytes를 채운다. out.transform은 바꾸지 않는다.
//
// 오류: 주소 방식이 Border거나 globalMipCount가 원본 mip 수보다 작거나 31을 넘으면, 맞춘 header가
// 검증을 못 지나면 InvalidArgument, 압축 크기가 uint32를 넘으면 CapacityExceeded, 할당 실패는 그
// 오류다.
ROCKS_TEXTURETOOLS_API Result<void>
BuildSparseVolumeTextureFrame(const SparseVolumeTextureSource& source,
                              const SparseVolumeTextureAddressing& addressing, int32 globalMipCount,
                              SparseVolumeTextureFrameData& out, Array<uint8>& streamable) noexcept;

// 압축 tile 하나를 덧댄 18³ voxel 바이트로 푼다(올리기 CS의 CPU 거울 — 48.7절 4). root는 rootData,
// streamable은 streamable 바이트다. out은 18³ × voxel byte로 바뀐다(빈 voxel은 양자화 fallback
// 바이트).
//
// 오류: tile·attribute가 범위 밖이거나 속성이 없으면 InvalidArgument, 바이트가 모자라면
// CorruptData다.
ROCKS_TEXTURETOOLS_API Result<void>
DecompressSparseVolumeTextureTile(const SparseVolumeTextureFrameData& frame, Span<const uint8> root,
                                  Span<const uint8> streamable, uint32 tile, int32 attribute,
                                  Array<uint8>& out) noexcept;

} // namespace rocks
