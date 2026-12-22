#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTextureData.h>
#include <TextureTools/SparseVolumeTextureBuild.h>

#include <string.h>

// SVT 빌더 시험이다(Docs/Design/Renderer 48.5절 (a)·48.7절 5): dense·provider 입력이 같은 원본, mip
// 0 voxel이 입력 바이트와 같음, fallback page 미할당, 위 mip = 아래 8개 평균, 테두리(주소 모드 셋),
// 같은 tile 합침과 다른 tile 구분, 압축·풀기 왕복과 root·streamable 나눔, 오류 경우.
using namespace rocks;
namespace sparse_volume_texture_build_tests_file {

using graphics::PixelFormat;

namespace {

constexpr PixelFormat FormatA = PixelFormat::R16Float;
constexpr PixelFormat FormatB = PixelFormat::RGBA8Unorm;

// 구 안은 0.1..1.0 무늬, 밖은 0(fallback)이다.
float PatternValue(const IntVec3& coord, const IntVec3& center, int32 radius) noexcept {
    const int32 dx = coord.x - center.x;
    const int32 dy = coord.y - center.y;
    const int32 dz = coord.z - center.z;
    if (dx * dx + dy * dy + dz * dz > radius * radius) {
        return 0.0f;
    }

    return float((coord.x * 7 + coord.y * 3 + coord.z * 5) % 10 + 1) / 10.0f;
}

Vec4 PatternB(float value) noexcept {
    return Vec4(value, value * 0.5f, 0.0f, value);
}

Vec4 Quantize(PixelFormat format, const Vec4& value) noexcept {
    uint8 bytes[16] = {};
    graphics::WriteSparseVolumeVoxel(bytes, 0, format, value);
    return graphics::ReadSparseVolumeVoxel(bytes, 0, format);
}

bool SameVec(const Vec4& left, const Vec4& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z && left.w == right.w;
}

// AABB 크기의 dense 배열 A·B를 무늬로 채운다.
struct DenseVolume {
    DenseVolume(Allocator& allocator, const IntVec3& minimum, const IntVec3& maximum,
                const IntVec3& center, int32 radius) noexcept
        : a(allocator), b(allocator) {
        info.aabbMin = minimum;
        info.aabbMax = maximum;
        info.formatA = FormatA;
        info.formatB = FormatB;
        const IntVec3 size = maximum - minimum;
        const usize count = usize(size.x) * usize(size.y) * usize(size.z);
        REQUIRE(a.TryResize(count * graphics::SparseVolumeVoxelBytes(FormatA)));
        REQUIRE(b.TryResize(count * graphics::SparseVolumeVoxelBytes(FormatB)));
        usize index = 0;
        for (int32 z = 0; z < size.z; ++z) {
            for (int32 y = 0; y < size.y; ++y) {
                for (int32 x = 0; x < size.x; ++x) {
                    const float value = PatternValue(minimum + IntVec3(x, y, z), center, radius);
                    graphics::WriteSparseVolumeVoxel(a.Data(), int64(index), FormatA,
                                                     Vec4(value, 0, 0, 0));
                    graphics::WriteSparseVolumeVoxel(b.Data(), int64(index), FormatB,
                                                     PatternB(value));
                    ++index;
                }
            }
        }
    }

    SparseVolumeTextureCreateInfo info;
    Array<uint8> a;
    Array<uint8> b;
};

// 같은 무늬를 0이 아닌 voxel만 방문하는 provider다.
class PatternProvider final : public SparseVolumeTextureVoxelProvider {
public:
    PatternProvider(const SparseVolumeTextureCreateInfo& info, const IntVec3& center,
                    int32 radius) noexcept
        : info_(info), center_(center), radius_(radius) {
    }

    SparseVolumeTextureCreateInfo CreateInfo() const noexcept override {
        return info_;
    }

    void Visit(SparseVolumeTextureVoxelVisitor& visitor) const noexcept override {
        for (int32 z = info_.aabbMin.z; z < info_.aabbMax.z; ++z) {
            for (int32 y = info_.aabbMin.y; y < info_.aabbMax.y; ++y) {
                for (int32 x = info_.aabbMin.x; x < info_.aabbMax.x; ++x) {
                    const IntVec3 coord(x, y, z);
                    const float value = PatternValue(coord, center_, radius_);
                    if (value == 0.0f) {
                        continue;
                    }

                    visitor.OnVoxel(coord, 0, 0, value);
                    if (info_.formatB == PixelFormat::Unknown) {
                        continue;
                    }

                    const Vec4 b = PatternB(value);
                    visitor.OnVoxel(coord, 1, 0, b.x);
                    visitor.OnVoxel(coord, 1, 1, b.y);
                    visitor.OnVoxel(coord, 1, 2, b.z);
                    visitor.OnVoxel(coord, 1, 3, b.w);
                }
            }
        }

        if (outside) {
            visitor.OnVoxel(info_.aabbMax, 0, 0, 1.0f);
        }
    }

    bool outside = false;

private:
    SparseVolumeTextureCreateInfo info_;
    IntVec3 center_;
    int32 radius_;
};

// 쿠킹 프레임에서 mip의 voxel 하나를 읽는다(page가 없으면 양자화 fallback, 테두리는 local −1..16).
Vec4 FrameVoxel(Allocator& allocator, const SparseVolumeTextureFrameData& frame,
                const Array<uint8>& streamable, int32 mip, const IntVec3& page,
                const IntVec3& local, int32 attribute) noexcept {
    const PixelFormat format = SparseVolumeAttributeFormat(frame.header, attribute);
    const SparseVolumeTextureMipPages& range = frame.topology.mips[usize(mip)];
    for (uint32 index = range.pageOffset; index < range.pageOffset + range.pageCount; ++index) {
        if (!(graphics::UnpackSparseVolumePageCoord(frame.topology.pageCoords[index]) == page)) {
            continue;
        }

        Array<uint8> padded(allocator);
        const bool decompressed = static_cast<bool>(DecompressSparseVolumeTextureTile(
            frame, frame.rootData.View(), streamable.View(), frame.topology.tileIndices[index],
            attribute, padded));
        CHECK(decompressed);
        if (!decompressed) {
            return Vec4();
        }

        const int32 side = graphics::SparseVolumeTilePaddedSize;
        const int64 voxel = (int64(local.z + 1) * side + (local.y + 1)) * side + (local.x + 1);
        return graphics::ReadSparseVolumeVoxel(padded.Data(), voxel, format);
    }

    return Quantize(format, SparseVolumeAttributeFallback(frame.header, attribute));
}

SparseVolumeTextureAddressing AddressingFor(const IntVec3& resolution,
                                            TextureAddress mode) noexcept {
    SparseVolumeTextureAddressing addressing;
    addressing.volumeResolution = resolution;
    addressing.addressX = mode;
    addressing.addressY = mode;
    addressing.addressZ = mode;
    return addressing;
}

} // namespace

// dense와 provider가 같은 원본을 만들고, mip 0 voxel은 입력 바이트이며 fallback page는 할당하지
// 않는다.
TEST(SparseVolumeTextureBuild_SourceFromDenseAndProvider) {
    SystemAllocator allocator;
    const IntVec3 center(20, 10, 5);
    DenseVolume dense(allocator, IntVec3(0, 0, 0), IntVec3(64, 20, 10), center, 8);
    SparseVolumeTextureSource fromDense(allocator);
    REQUIRE(CreateSparseVolumeTextureSourceFromDense(dense.info, dense.a.View(), dense.b.View(),
                                                     fromDense));
    PatternProvider provider(dense.info, center, 8);
    SparseVolumeTextureSource fromProvider(allocator);
    REQUIRE(CreateSparseVolumeTextureSource(provider, fromProvider));

    REQUIRE(fromDense.mips.Size() == 1 && fromProvider.mips.Size() == 1);
    const SparseVolumeTextureSourceMip& denseMip = fromDense.mips[0];
    const SparseVolumeTextureSourceMip& providerMip = fromProvider.mips[0];
    CHECK(denseMip.tileCount == providerMip.tileCount);
    REQUIRE(denseMip.pageTable.Size() == providerMip.pageTable.Size());
    CHECK(memcmp(denseMip.pageTable.Data(), providerMip.pageTable.Data(),
                 denseMip.pageTable.Size() * sizeof(uint32)) == 0);
    for (int32 attribute = 0; attribute < graphics::SparseVolumeAttributeCount; ++attribute) {
        REQUIRE(denseMip.tileData[attribute].Size() == providerMip.tileData[attribute].Size());
        CHECK(memcmp(denseMip.tileData[attribute].Data(), providerMip.tileData[attribute].Data(),
                     denseMip.tileData[attribute].Size()) == 0);
    }

    // 구(x 12..28)가 닿는 page는 x 0·1 두 개뿐이다(page table 4×2×1 중) — 나머지는 데이터가 없다.
    CHECK(fromDense.header.pageTableResolution == IntVec3(4, 2, 1));
    CHECK(denseMip.tileCount == 4);
    CHECK(denseMip.pageTable[2] == 0 && denseMip.pageTable[3] == 0);

    const SparseVolumeTextureAddressing addressing =
        AddressingFor(IntVec3(64, 20, 10), TextureAddress::Clamp);
    usize index = 0;
    for (int32 z = 0; z < 10; ++z) {
        for (int32 y = 0; y < 20; ++y) {
            for (int32 x = 0; x < 64; ++x) {
                const IntVec3 coord(x, y, z);
                const Vec4 a =
                    graphics::ReadSparseVolumeVoxel(dense.a.Data(), int64(index), FormatA);
                const Vec4 b =
                    graphics::ReadSparseVolumeVoxel(dense.b.Data(), int64(index), FormatB);
                CHECK(SameVec(LoadSparseVolumeTextureVoxel(fromDense, coord, 0, 0, addressing), a));
                CHECK(SameVec(LoadSparseVolumeTextureVoxel(fromDense, coord, 0, 1, addressing), b));
                ++index;
            }
        }
    }
}

// page 경계가 아닌 AABB 최소도 voxel마다 자기 page에 들어간다(UE 행 시작 오류 정정).
TEST(SparseVolumeTextureBuild_UnalignedDense) {
    SystemAllocator allocator;
    const IntVec3 center(30, 9, 9);
    DenseVolume dense(allocator, IntVec3(21, 3, 5), IntVec3(40, 17, 19), center, 6);
    SparseVolumeTextureSource source(allocator);
    REQUIRE(CreateSparseVolumeTextureSourceFromDense(dense.info, dense.a.View(), dense.b.View(),
                                                     source));
    const SparseVolumeTextureAddressing addressing =
        AddressingFor(IntVec3(40, 19, 19), TextureAddress::Clamp);
    usize index = 0;
    for (int32 z = 5; z < 19; ++z) {
        for (int32 y = 3; y < 17; ++y) {
            for (int32 x = 21; x < 40; ++x) {
                const Vec4 a =
                    graphics::ReadSparseVolumeVoxel(dense.a.Data(), int64(index), FormatA);
                CHECK(SameVec(
                    LoadSparseVolumeTextureVoxel(source, IntVec3(x, y, z), 0, 0, addressing), a));
                ++index;
            }
        }
    }
}

// 프레임: 위 mip = 아래 8개 평균, 테두리 = 주소 방식 이웃, 압축·풀기 왕복, root·streamable 나눔.
TEST(SparseVolumeTextureBuild_FrameMipsBordersAndCompression) {
    SystemAllocator allocator;
    const IntVec3 resolution(64, 20, 10);
    const IntVec3 center(20, 10, 5);
    DenseVolume dense(allocator, IntVec3(0, 0, 0), resolution, center, 8);
    SparseVolumeTextureSource source(allocator);
    REQUIRE(CreateSparseVolumeTextureSourceFromDense(dense.info, dense.a.View(), dense.b.View(),
                                                     source));

    const TextureAddress modes[] = {TextureAddress::Wrap, TextureAddress::Clamp,
                                    TextureAddress::Mirror};
    for (TextureAddress mode : modes) {
        const SparseVolumeTextureAddressing addressing = AddressingFor(resolution, mode);
        const int32 mipCount = SparseVolumeTextureMipCount(IntVec3(), resolution);
        CHECK(mipCount == 3);
        SparseVolumeTextureFrameData frame(allocator);
        Array<uint8> streamable(allocator);
        REQUIRE(BuildSparseVolumeTextureFrame(source, addressing, mipCount, frame, streamable));
        CHECK(ValidateSparseVolumeTextureFrame(frame));
        CHECK(frame.mipCount == 3);
        CHECK(frame.streamableBytes == streamable.Size());
        CHECK(frame.streaming.firstStreamingTile == 1);
        CHECK(frame.rootData.Size() == SparseVolumeRootTileBytes(frame.streaming));
        CHECK(frame.topology.mips[2].pageOffset == 0 && frame.topology.mips[2].pageCount == 1);

        // mip 0 안쪽은 원본, 테두리는 주소 방식으로 읽은 이웃이다.
        const IntVec3 page0(0, 0, 0);
        const IntVec3 interior[] = {IntVec3(3, 4, 5), IntVec3(15, 15, 9), IntVec3(0, 0, 0)};
        for (const IntVec3& local : interior) {
            for (int32 attribute = 0; attribute < 2; ++attribute) {
                CHECK(
                    SameVec(FrameVoxel(allocator, frame, streamable, 0, page0, local, attribute),
                            LoadSparseVolumeTextureVoxel(source, local, 0, attribute, addressing)));
            }
        }

        const IntVec3 borders[] = {IntVec3(-1, 4, 5), IntVec3(16, 7, 3),   IntVec3(5, -1, 2),
                                   IntVec3(5, 16, 2), IntVec3(-1, -1, -1), IntVec3(16, 16, 16)};
        for (const IntVec3& local : borders) {
            for (int32 attribute = 0; attribute < 2; ++attribute) {
                CHECK(
                    SameVec(FrameVoxel(allocator, frame, streamable, 0, page0, local, attribute),
                            LoadSparseVolumeTextureVoxel(source, local, 0, attribute, addressing)));
            }
        }

        // mip 1 voxel = mip 0 8개 평균(형식으로 양자화).
        const IntVec3 mip1Voxels[] = {IntVec3(5, 2, 1), IntVec3(10, 5, 2), IntVec3(12, 7, 4)};
        for (const IntVec3& voxel : mip1Voxels) {
            for (int32 attribute = 0; attribute < 2; ++attribute) {
                Vec4 sum;
                for (int32 offset = 0; offset < 8; ++offset) {
                    const IntVec3 child(offset & 1, (offset >> 1) & 1, (offset >> 2) & 1);
                    const Vec4 value = LoadSparseVolumeTextureVoxel(source, voxel * 2 + child, 0,
                                                                    attribute, addressing);
                    sum = Vec4(sum.x + value.x, sum.y + value.y, sum.z + value.z, sum.w + value.w);
                }

                const PixelFormat format = attribute == 0 ? FormatA : FormatB;
                const Vec4 expected =
                    Quantize(format, Vec4(sum.x / 8.0f, sum.y / 8.0f, sum.z / 8.0f, sum.w / 8.0f));
                const IntVec3 page = voxel / graphics::SparseVolumeTileSize;
                CHECK(SameVec(FrameVoxel(allocator, frame, streamable, 1, page,
                                         voxel - page * graphics::SparseVolumeTileSize, attribute),
                              expected));
            }
        }

        // 모든 page의 부모는 바로 위 mip의 (page / 2)다.
        for (int32 mip = 0; mip + 1 < frame.mipCount; ++mip) {
            const SparseVolumeTextureMipPages& range = frame.topology.mips[usize(mip)];
            for (uint32 index = range.pageOffset; index < range.pageOffset + range.pageCount;
                 ++index) {
                const IntVec3 page =
                    graphics::UnpackSparseVolumePageCoord(frame.topology.pageCoords[index]);
                const uint32 parent = frame.topology.parentIndices[index];
                CHECK(graphics::UnpackSparseVolumePageCoord(frame.topology.pageCoords[parent]) ==
                      page / 2);
            }
        }
    }
}

// 같은 tile 바이트는 하나로 합치고 다른 tile은 따로 둔다.
TEST(SparseVolumeTextureBuild_TileDeduplication) {
    SystemAllocator allocator;
    const IntVec3 resolution(64, 16, 16);
    SparseVolumeTextureCreateInfo info;
    info.aabbMax = resolution;
    info.formatA = PixelFormat::R32Float;
    const usize voxels = usize(64) * 16 * 16;
    Array<uint8> constant(allocator);
    REQUIRE(constant.TryResize(voxels * 4));
    for (usize index = 0; index < voxels; ++index) {
        graphics::WriteSparseVolumeVoxel(constant.Data(), int64(index), PixelFormat::R32Float,
                                         Vec4(0.5f, 0, 0, 0));
    }

    // 상수 볼륨(Wrap): mip 0 page 4개·mip 1 2개·mip 2 1개가 모두 같은 tile이다.
    {
        SparseVolumeTextureSource source(allocator);
        REQUIRE(CreateSparseVolumeTextureSourceFromDense(info, constant.View(), {}, source));
        SparseVolumeTextureFrameData frame(allocator);
        Array<uint8> streamable(allocator);
        REQUIRE(BuildSparseVolumeTextureFrame(
            source, AddressingFor(resolution, TextureAddress::Wrap), 3, frame, streamable));
        CHECK(frame.topology.pageCoords.Size() == 7);
        CHECK(SparseVolumeTileCount(frame.streaming) == 1);
        for (uint32 tile : frame.topology.tileIndices) {
            CHECK(tile == 0);
        }

        CHECK(streamable.IsEmpty());
        CHECK(frame.streamableBytes == 0);
    }

    // 한 page만 다른 값이면 그 page와 그 page가 섞인 위 mip은 다른 tile이다.
    {
        graphics::WriteSparseVolumeVoxel(constant.Data(), 5, PixelFormat::R32Float,
                                         Vec4(0.75f, 0, 0, 0));
        SparseVolumeTextureSource source(allocator);
        REQUIRE(CreateSparseVolumeTextureSourceFromDense(info, constant.View(), {}, source));
        SparseVolumeTextureFrameData frame(allocator);
        Array<uint8> streamable(allocator);
        REQUIRE(BuildSparseVolumeTextureFrame(
            source, AddressingFor(resolution, TextureAddress::Clamp), 3, frame, streamable));
        CHECK(ValidateSparseVolumeTextureFrame(frame));
        CHECK(SparseVolumeTileCount(frame.streaming) > 1);
        const Vec4 changed =
            FrameVoxel(allocator, frame, streamable, 0, IntVec3(0, 0, 0), IntVec3(5, 0, 0), 0);
        CHECK(changed.x == 0.75f);
        const Vec4 same =
            FrameVoxel(allocator, frame, streamable, 0, IntVec3(3, 0, 0), IntVec3(5, 0, 0), 0);
        CHECK(same.x == 0.5f);
    }
}

// 빈 voxel만 있는 볼륨은 page가 없고 root도 없다.
TEST(SparseVolumeTextureBuild_EmptyVolume) {
    SystemAllocator allocator;
    SparseVolumeTextureCreateInfo info;
    info.aabbMax = IntVec3(32, 32, 32);
    info.formatA = PixelFormat::R8Unorm;
    info.fallbackA = Vec4(0.25f, 0, 0, 0);
    Array<uint8> dense(allocator);
    REQUIRE(dense.TryResize(usize(32) * 32 * 32));
    for (uint8& voxel : dense) {
        voxel = uint8(0.25f * 255.0f);
    }

    SparseVolumeTextureSource source(allocator);
    REQUIRE(CreateSparseVolumeTextureSourceFromDense(info, dense.View(), {}, source));
    CHECK(source.mips[0].tileCount == 0);
    CHECK(source.quantizedFallback[0].x == float(uint8(0.25f * 255.0f)) / 255.0f);
    SparseVolumeTextureFrameData frame(allocator);
    Array<uint8> streamable(allocator);
    REQUIRE(BuildSparseVolumeTextureFrame(
        source, AddressingFor(IntVec3(32, 32, 32), TextureAddress::Wrap), 2, frame, streamable));
    CHECK(ValidateSparseVolumeTextureFrame(frame));
    CHECK(frame.topology.pageCoords.IsEmpty());
    CHECK(frame.rootData.IsEmpty() && streamable.IsEmpty());
    CHECK(frame.streaming.firstStreamingTile == 0);
}

// 오류: 입력 조건·주소 방식·mip 수·배열 크기·provider 범위 밖·풀기 인자와 잘린 바이트.
TEST(SparseVolumeTextureBuild_Errors) {
    SystemAllocator allocator;
    SparseVolumeTextureSource source(allocator);
    SparseVolumeTextureCreateInfo info;
    info.aabbMax = IntVec3(16, 16, 16);
    info.formatA = PixelFormat::R8Unorm;
    Array<uint8> dense(allocator);
    REQUIRE(dense.TryResize(usize(16) * 16 * 16));
    dense[0] = 200;

    SparseVolumeTextureCreateInfo empty = info;
    empty.aabbMax = IntVec3(16, 0, 16);
    CHECK(CreateSparseVolumeTextureSourceFromDense(empty, dense.View(), {}, source).Error() ==
          ErrorCode::InvalidArgument);
    SparseVolumeTextureCreateInfo negative = info;
    negative.aabbMin = IntVec3(-1, 0, 0);
    CHECK(CreateSparseVolumeTextureSourceFromDense(negative, dense.View(), {}, source).Error() ==
          ErrorCode::InvalidArgument);
    SparseVolumeTextureCreateInfo noAttribute = info;
    noAttribute.formatA = PixelFormat::Unknown;
    CHECK(CreateSparseVolumeTextureSourceFromDense(noAttribute, {}, {}, source).Error() ==
          ErrorCode::InvalidArgument);
    SparseVolumeTextureCreateInfo badFormat = info;
    badFormat.formatA = PixelFormat::BC1Unorm;
    CHECK(CreateSparseVolumeTextureSourceFromDense(badFormat, dense.View(), {}, source).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(CreateSparseVolumeTextureSourceFromDense(info, Span<const uint8>(dense.Data(), 10), {},
                                                   source)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(source.mips.IsEmpty());

    PatternProvider outside(info, IntVec3(8, 8, 8), 4);
    outside.outside = true;
    CHECK(CreateSparseVolumeTextureSource(outside, source).Error() == ErrorCode::InvalidArgument);
    CHECK(source.mips.IsEmpty());

    REQUIRE(CreateSparseVolumeTextureSourceFromDense(info, dense.View(), {}, source));
    SparseVolumeTextureFrameData frame(allocator);
    Array<uint8> streamable(allocator);
    CHECK(BuildSparseVolumeTextureFrame(source,
                                        AddressingFor(IntVec3(16, 16, 16), TextureAddress::Border),
                                        1, frame, streamable)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(BuildSparseVolumeTextureFrame(source,
                                        AddressingFor(IntVec3(16, 16, 16), TextureAddress::Wrap), 0,
                                        frame, streamable)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(BuildSparseVolumeTextureFrame(source,
                                        AddressingFor(IntVec3(16, 16, 16), TextureAddress::Wrap),
                                        32, frame, streamable)
              .Error() == ErrorCode::InvalidArgument);

    REQUIRE(BuildSparseVolumeTextureFrame(
        source, AddressingFor(IntVec3(16, 16, 16), TextureAddress::Wrap), 1, frame, streamable));
    Array<uint8> padded(allocator);
    CHECK(DecompressSparseVolumeTextureTile(frame, frame.rootData.View(), streamable.View(), 0, 0,
                                            padded));
    CHECK(DecompressSparseVolumeTextureTile(frame, frame.rootData.View(), streamable.View(), 0, 1,
                                            padded)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(DecompressSparseVolumeTextureTile(frame, frame.rootData.View(), streamable.View(), 1, 0,
                                            padded)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(DecompressSparseVolumeTextureTile(
              frame, Span<const uint8>(frame.rootData.Data(), frame.rootData.Size() - 1),
              streamable.View(), 0, 0, padded)
              .Error() == ErrorCode::CorruptData);
}

} // namespace sparse_volume_texture_build_tests_file
