#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTextureFrame.h>

#include <string.h>

// SVT 프레임 상주 byte 시험이다(Docs/Design/Renderer 48.11절 9 SVT5d): 배치, 왕복, 손상.
using namespace rocks;
namespace sparse_volume_texture_frame_tests_file {

using graphics::PixelFormat;

namespace {

constexpr uint32 FrameTileBytes = graphics::SparseVolumeOccupancyBytesPerPaddedTile + 3;
// 상주 byte 앞의 u32 여섯이 놓인 순서다.
enum ResidentWord : usize {
    VersionWord,
    MipsWord,
    PagesWord,
    TilesWord,
    FirstWord,
    RootWord
};

// mip 둘(root와 streaming tile 하나)인 R8Unorm 프레임이다. voxel은 tile마다 셋이다.
void MakeTwoMipFrame(SparseVolumeTextureFrameData& frame) noexcept {
    frame.header =
        MakeSparseVolumeTextureHeader(IntVec3(0, 0, 0), IntVec3(32, 16, 16), PixelFormat::R8Unorm,
                                      PixelFormat::Unknown, Vec4(0.5f, 0, 0, 0), Vec4());
    frame.mipCount = 2;
    REQUIRE(frame.topology.mips.TryResize(2));
    frame.topology.mips[0] = SparseVolumeTextureMipPages{1, 1};
    frame.topology.mips[1] = SparseVolumeTextureMipPages{0, 1};
    REQUIRE(frame.topology.pageCoords.TryPushBack(0u));
    REQUIRE(frame.topology.pageCoords.TryPushBack(
        graphics::PackSparseVolumePageCoord(IntVec3(1, 0, 0))));
    for (uint32 tile = 0; tile < 2; ++tile) {
        REQUIRE(frame.topology.tileIndices.TryPushBack(tile));
        REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(tile * FrameTileBytes));
        REQUIRE(frame.streaming.voxelCountsA.TryPushBack(uint16(3)));
    }

    REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(2 * FrameTileBytes));
    REQUIRE(frame.topology.parentIndices.TryPushBack(graphics::SparseVolumeNoParent));
    REQUIRE(frame.topology.parentIndices.TryPushBack(0u));
    frame.streaming.firstStreamingTile = 1;
    REQUIRE(frame.rootData.TryResize(FrameTileBytes));
    for (uint32 index = 0; index < FrameTileBytes; ++index) {
        frame.rootData[index] = static_cast<uint8>(index * 7);
    }

    frame.streamableBytes = FrameTileBytes;
}

// 데이터가 없는(page 0개) 프레임이다.
void MakeEmptyFrame(SparseVolumeTextureFrameData& frame) noexcept {
    frame.header =
        MakeSparseVolumeTextureHeader(IntVec3(0, 0, 0), IntVec3(1, 1, 1), PixelFormat::R16Float,
                                      PixelFormat::RGBA8Unorm, Vec4(), Vec4());
    frame.mipCount = 1;
    REQUIRE(frame.topology.mips.TryResize(1));
    REQUIRE(frame.streaming.tileDataOffsets.TryPushBack(0u));
}

template <class T>
bool SameArray(const Array<T>& left, const Array<T>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size() * sizeof(T)) == 0);
}

void CheckSameFrame(const SparseVolumeTextureFrameData& left,
                    const SparseVolumeTextureFrameData& right) noexcept {
    CHECK(left.mipCount == right.mipCount && left.streamableBytes == right.streamableBytes);
    CHECK(left.header.pageTableResolution == right.header.pageTableResolution);
    CHECK(left.header.formatA == right.header.formatA &&
          left.header.formatB == right.header.formatB);
    REQUIRE(left.topology.mips.Size() == right.topology.mips.Size());
    for (usize mip = 0; mip < left.topology.mips.Size(); ++mip) {
        CHECK(left.topology.mips[mip].pageOffset == right.topology.mips[mip].pageOffset);
        CHECK(left.topology.mips[mip].pageCount == right.topology.mips[mip].pageCount);
    }

    CHECK(SameArray(left.topology.pageCoords, right.topology.pageCoords));
    CHECK(SameArray(left.topology.tileIndices, right.topology.tileIndices));
    CHECK(SameArray(left.topology.parentIndices, right.topology.parentIndices));
    CHECK(SameArray(left.streaming.tileDataOffsets, right.streaming.tileDataOffsets));
    CHECK(SameArray(left.streaming.voxelCountsA, right.streaming.voxelCountsA));
    CHECK(left.streaming.firstStreamingTile == right.streaming.firstStreamingTile);
    CHECK(SameArray(left.rootData, right.rootData));
}

ErrorCode DecodeError(Allocator& allocator, const SparseVolumeTextureFrameData& frame,
                      Span<const uint8> bytes, uint64 streamable) noexcept {
    SparseVolumeTextureFrameData out(allocator);
    return DecodeSparseVolumeTextureFrame(frame.header, bytes, streamable, out).Error();
}

} // namespace

// 풀면 쓴 프레임과 같다. 이미 값이 든 프레임에 풀어도 앞 값이 남지 않는다.
TEST(SparseVolumeTextureFrame_RoundTrips) {
    SystemAllocator allocator;
    SparseVolumeTextureFrameData twoMips(allocator);
    SparseVolumeTextureFrameData empty(allocator);
    MakeTwoMipFrame(twoMips);
    MakeEmptyFrame(empty);
    SparseVolumeTextureFrameData out(allocator);
    for (const SparseVolumeTextureFrameData* frame : {&twoMips, &empty, &twoMips}) {
        Array<uint8> bytes(allocator);
        REQUIRE(EncodeSparseVolumeTextureFrame(*frame, bytes));
        REQUIRE(DecodeSparseVolumeTextureFrame(frame->header, bytes.View(), frame->streamableBytes,
                                               out));
        CheckSameFrame(*frame, out);
    }
}

// 저장 형식이므로 자리마다 값을 고정한다.
TEST(SparseVolumeTextureFrame_LayoutIsFixed) {
    SystemAllocator allocator;
    SparseVolumeTextureFrameData frame(allocator);
    MakeTwoMipFrame(frame);
    Array<uint8> bytes(allocator);
    REQUIRE(EncodeSparseVolumeTextureFrame(frame, bytes));

    const uint32 words[] = {SparseVolumeTextureResidentVersion,
                            2,
                            2,
                            2,
                            1,
                            FrameTileBytes,
                            1,
                            1,
                            0,
                            1,
                            0,
                            graphics::PackSparseVolumePageCoord(IntVec3(1, 0, 0)),
                            0,
                            1,
                            graphics::SparseVolumeNoParent,
                            0,
                            0,
                            FrameTileBytes,
                            2 * FrameTileBytes};
    constexpr usize wordCount = sizeof(words) / sizeof(words[0]);
    constexpr usize countBytes = 2 * sizeof(uint16);
    REQUIRE(bytes.Size() == sizeof(words) + countBytes + FrameTileBytes);
    for (usize index = 0; index < wordCount; ++index) {
        CHECK(LoadLittleEndian<uint32>(bytes.Data() + index * sizeof(uint32)) == words[index]);
    }

    CHECK(LoadLittleEndian<uint16>(bytes.Data() + sizeof(words)) == 3);
    CHECK(memcmp(bytes.Data() + sizeof(words) + countBytes, frame.rootData.Data(),
                 FrameTileBytes) == 0);
    CHECK(SparseVolumeTextureResidentVersion == 1);
}

// 잘못된 프레임은 쓰지 않는다. 자르거나 늘리거나 판·개수·내용을 바꾼 byte는 CorruptData이고, 큰
// 개수가 적혀 있어도 그만큼 메모리를 잡지 않는다.
TEST(SparseVolumeTextureFrame_RejectsDamage) {
    SystemAllocator allocator;
    SparseVolumeTextureFrameData frame(allocator);
    MakeTwoMipFrame(frame);
    Array<uint8> bytes(allocator);
    REQUIRE(frame.rootData.TryPopBack());
    CHECK(EncodeSparseVolumeTextureFrame(frame, bytes).Error() == ErrorCode::CorruptData);
    CHECK(bytes.IsEmpty());
    REQUIRE(frame.rootData.TryPushBack(uint8(1)));
    REQUIRE(EncodeSparseVolumeTextureFrame(frame, bytes));
    const Span<const uint8> whole = bytes.View();
    for (usize size = 0; size < whole.Size(); ++size) {
        CHECK(DecodeError(allocator, frame, whole.Slice(0, size), frame.streamableBytes) ==
              ErrorCode::CorruptData);
    }

    CHECK(DecodeError(allocator, frame, whole, frame.streamableBytes + 1) ==
          ErrorCode::CorruptData);
    for (const usize word : {usize{VersionWord}, usize{MipsWord}, usize{PagesWord},
                             usize{TilesWord}, usize{FirstWord}, usize{RootWord}}) {
        for (const uint32 value : {0u, 7u, 0xffffffffu}) {
            Array<uint8> damaged(allocator);
            REQUIRE(damaged.TryAppend(whole));
            StoreLittleEndian<uint32>(damaged.Data() + word * sizeof(uint32), value);
            CHECK(DecodeError(allocator, frame, damaged.View(), frame.streamableBytes) ==
                  ErrorCode::CorruptData);
        }
    }

    REQUIRE(bytes.TryPushBack(uint8(0)));
    CHECK(DecodeError(allocator, frame, bytes.View(), frame.streamableBytes) ==
          ErrorCode::CorruptData);
    REQUIRE(bytes.TryPopBack());

    // 개수는 맞고 내용만 틀리면 프레임 검증이 잡는다(부모 번호).
    constexpr usize parentWord = 14;
    StoreLittleEndian<uint32>(bytes.Data() + parentWord * sizeof(uint32), 0);
    CHECK(DecodeError(allocator, frame, bytes.View(), frame.streamableBytes) ==
          ErrorCode::CorruptData);
}

} // namespace sparse_volume_texture_frame_tests_file
