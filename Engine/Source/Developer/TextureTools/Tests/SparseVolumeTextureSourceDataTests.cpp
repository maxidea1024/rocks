#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTextureSourceFrame.h>
#include <TextureTools/SparseVolumeTextureSourceData.h>

// sparse volume texture 원본 bulk 시험이다(Docs/Design/Renderer 48.11절 4·9 SVT5c): 하나씩 쓴
// 결과가 빌더 원본을 부호화한 것과 같음, 배치, 왕복, 손상, 입력 오류, 할당 실패, 에셋 크기 칸.
using namespace rocks;
namespace sparse_volume_texture_source_data_tests_file {

using graphics::PixelFormat;

namespace {

constexpr usize HeaderBytes = 8;

struct Box {
    IntVec3 minimum;
    IntVec3 maximum;
    int32 attribute = 0;
    int32 component = 0;
    float value = 0.0f;
};

// 상자들을 voxel마다 방문하는 provider다.
class BoxProvider final : public SparseVolumeTextureVoxelProvider {
public:
    BoxProvider(const SparseVolumeTextureCreateInfo& info, Span<const Box> boxes) noexcept
        : info_(info), boxes_(boxes) {
    }

    SparseVolumeTextureCreateInfo CreateInfo() const noexcept override {
        return info_;
    }

    void Visit(SparseVolumeTextureVoxelVisitor& visitor) const noexcept override {
        for (const Box& box : boxes_) {
            for (int32 z = box.minimum.z; z < box.maximum.z; ++z) {
                for (int32 y = box.minimum.y; y < box.maximum.y; ++y) {
                    for (int32 x = box.minimum.x; x < box.maximum.x; ++x) {
                        visitor.OnVoxel(IntVec3(x, y, z), box.attribute, box.component, box.value);
                    }
                }
            }
        }
    }

private:
    SparseVolumeTextureCreateInfo info_;
    Span<const Box> boxes_;
};

// 두 속성, 16의 배수가 아닌 AABB, 0이 아닌 fallback이다.
SparseVolumeTextureCreateInfo TwoAttributes() noexcept {
    SparseVolumeTextureCreateInfo info;
    info.aabbMin = IntVec3(5, 17, 0);
    info.aabbMax = IntVec3(70, 60, 33);
    info.formatA = PixelFormat::R8Unorm;
    info.formatB = PixelFormat::RG16Float;
    info.fallbackA = Vec4(0.5f, 0.0f, 0.0f, 0.0f);
    info.fallbackB = Vec4(0.0f, 2.0f, 0.0f, 0.0f);
    return info;
}

// page 경계를 넘는 것, 한 voxel, fallback과 같은 값(이미 있는 page 위와 없는 page)이 섞인다.
constexpr Box Boxes[] = {
    {IntVec3(5, 17, 0), IntVec3(20, 35, 3), 0, 0, 1.0f},
    {IntVec3(69, 59, 32), IntVec3(70, 60, 33), 1, 1, -3.0f},
    {IntVec3(40, 20, 10), IntVec3(41, 21, 11), 1, 0, 0.25f},
    {IntVec3(6, 18, 1), IntVec3(8, 19, 2), 0, 0, 0.5f},
    {IntVec3(48, 48, 16), IntVec3(60, 60, 30), 0, 0, 0.5f},
    {IntVec3(48, 48, 16), IntVec3(60, 60, 30), 1, 1, 2.0f},
};

// 상자를 Fill 또는 Write로 쓴다.
Result<void> WriteBoxes(SparseVolumeTextureSourceWriter& writer, Span<const Box> boxes, bool fill,
                        bool backwards) noexcept {
    for (usize at = 0; at < boxes.Size(); ++at) {
        const Box& box = boxes[backwards ? boxes.Size() - 1 - at : at];
        if (fill) {
            if (auto filled =
                    writer.Fill(box.minimum, box.maximum, box.attribute, box.component, box.value);
                !filled) {
                return filled;
            }

            continue;
        }

        for (int32 x = box.minimum.x; x < box.maximum.x; ++x) {
            for (int32 y = box.minimum.y; y < box.maximum.y; ++y) {
                for (int32 z = box.minimum.z; z < box.maximum.z; ++z) {
                    if (auto written =
                            writer.Write(IntVec3(x, y, z), box.attribute, box.component, box.value);
                        !written) {
                        return written;
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

// Boxes를 쓴 bulk다.
bool EncodeBoxes(Allocator& allocator, Array<uint8>& out) noexcept {
    SparseVolumeTextureSourceWriter writer(allocator);
    return writer.Begin(TwoAttributes()) && WriteBoxes(writer, Boxes, true, false) &&
           writer.Encode(out);
}

} // namespace

// 겹치지 않는 자리에 쓴 순서와 방법(Fill·Write)이 달라도, 빌더 원본을 부호화한 것과 같은 byte다.
TEST(SparseVolumeSourceData_WriterMatchesBuilder) {
    SystemAllocator allocator;
    const SparseVolumeTextureCreateInfo info = TwoAttributes();
    SparseVolumeTextureSource source(allocator);
    Array<uint8> expected(allocator);
    REQUIRE(CreateSparseVolumeTextureSource(BoxProvider(info, Boxes), source) &&
            EncodeSparseVolumeTextureSource(source, expected));

    // 네 번째 상자는 첫째와 겹치므로 거꾸로 쓸 때는 뺀다.
    const Box separate[] = {Boxes[0], Boxes[1], Boxes[2], Boxes[4], Boxes[5]};
    SparseVolumeTextureSource separateSource(allocator);
    Array<uint8> separateExpected(allocator);
    REQUIRE(CreateSparseVolumeTextureSource(BoxProvider(info, separate), separateSource) &&
            EncodeSparseVolumeTextureSource(separateSource, separateExpected));
    CHECK(!SameBytes(expected, separateExpected));

    SparseVolumeTextureSourceWriter writer(allocator);
    Array<uint8> bytes(allocator);
    for (const bool fill : {true, false}) {
        REQUIRE(writer.Begin(info) && WriteBoxes(writer, Boxes, fill, false));
        CHECK(writer.PageCount() == source.mips[0].tileCount && writer.Encode(bytes) &&
              SameBytes(bytes, expected));
        REQUIRE(writer.Begin(info) && WriteBoxes(writer, separate, fill, true));
        CHECK(writer.Encode(bytes) && SameBytes(bytes, separateExpected));
    }
}

// 배치 그대로다: 판, page 수, 오름차순 번호, 속성마다 이어진 voxel.
TEST(SparseVolumeSourceData_Layout) {
    SystemAllocator allocator;
    SparseVolumeTextureCreateInfo info;
    info.aabbMax = IntVec3(32, 16, 32);
    info.formatA = PixelFormat::R8Unorm;
    info.formatB = PixelFormat::R32Float;
    SparseVolumeTextureSourceWriter writer(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(writer.Begin(info));
    // 번호 3(x 1, z 1)을 먼저, 번호 1(x 1)을 나중에 쓴다.
    REQUIRE(writer.Write(IntVec3(17, 2, 19), 0, 0, 1.0f) &&
            writer.Write(IntVec3(31, 15, 15), 1, 0, 1.0f) && writer.Encode(bytes));
    constexpr usize Pages = 2;
    constexpr usize VoxelsA = HeaderBytes + Pages * 4;
    constexpr usize VoxelsB = VoxelsA + Pages * SparseVolumePageVoxels;
    REQUIRE(bytes.Size() == VoxelsB + Pages * SparseVolumePageVoxels * 4);
    CHECK(bytes[0] == SparseVolumeTextureSourceVersion && bytes[4] == Pages && bytes[8] == 1 &&
          bytes[12] == 3);
    // 1.0f의 마지막 두 byte는 0x80, 0x3f다.
    usize set = 0;
    for (usize index = VoxelsA; index < bytes.Size(); ++index) {
        set += bytes[index] != 0 ? 1 : 0;
    }

    CHECK(set == 3);
    CHECK(bytes[VoxelsA + SparseVolumePageVoxels + (3 * 16 + 2) * 16 + 1] == 255);
    CHECK(bytes[VoxelsB + SparseVolumePageVoxels * 4 - 2] == 0x80 &&
          bytes[VoxelsB + SparseVolumePageVoxels * 4 - 1] == 0x3f);
}

// 풀면 빌더 원본과 같은 프레임이 만들어지고, 다시 부호화하면 같은 byte다.
TEST(SparseVolumeSourceData_RoundTrip) {
    SystemAllocator allocator;
    const SparseVolumeTextureCreateInfo info = TwoAttributes();
    SparseVolumeTextureSource direct(allocator);
    SparseVolumeTextureSource decoded(allocator);
    Array<uint8> bytes(allocator);
    Array<uint8> again(allocator);
    REQUIRE(CreateSparseVolumeTextureSource(BoxProvider(info, Boxes), direct) &&
            EncodeSparseVolumeTextureSource(direct, bytes) &&
            DecodeSparseVolumeTextureSource(info, bytes.View(), decoded) &&
            EncodeSparseVolumeTextureSource(decoded, again));
    CHECK(SameBytes(bytes, again));

    SparseVolumeTextureAddressing addressing;
    addressing.volumeResolution = info.aabbMax;
    const int32 mips = SparseVolumeTextureMipCount(info.aabbMin, info.aabbMax);
    SparseVolumeTextureFrameData frames[2] = {SparseVolumeTextureFrameData(allocator),
                                              SparseVolumeTextureFrameData(allocator)};
    Array<uint8> streamable[2] = {Array<uint8>(allocator), Array<uint8>(allocator)};
    REQUIRE(BuildSparseVolumeTextureFrame(direct, addressing, mips, frames[0], streamable[0]) &&
            BuildSparseVolumeTextureFrame(decoded, addressing, mips, frames[1], streamable[1]));
    CHECK(SameBytes(streamable[0], streamable[1]) &&
          SameBytes(frames[0].rootData, frames[1].rootData) && streamable[0].Size() > 0);
}

// page가 없는 볼륨은 머리만 있고 모든 표본이 fallback이다.
TEST(SparseVolumeSourceData_EmptyVolume) {
    SystemAllocator allocator;
    SparseVolumeTextureCreateInfo info = TwoAttributes();
    info.aabbMin = IntVec3();
    info.aabbMax = IntVec3(1, 1, 1);
    SparseVolumeTextureSourceWriter writer(allocator);
    Array<uint8> bytes(allocator);
    SparseVolumeTextureSource source(allocator);
    REQUIRE(writer.Begin(info) && writer.Encode(bytes));
    CHECK(bytes.Size() == HeaderBytes && writer.PageCount() == 0);
    REQUIRE(DecodeSparseVolumeTextureSource(info, bytes.View(), source));
    SparseVolumeTextureAddressing addressing;
    addressing.volumeResolution = info.aabbMax;
    CHECK(LoadSparseVolumeTextureVoxel(source, IntVec3(), 0, 1, addressing).y == 2.0f);
}

// 잘린 것·남는 것, 다른 판, 틀린 page 수, 순서가 틀리거나 범위 밖인 번호는 CorruptData다.
TEST(SparseVolumeSourceData_Damage) {
    SystemAllocator allocator;
    const SparseVolumeTextureCreateInfo info = TwoAttributes();
    Array<uint8> bytes(allocator);
    REQUIRE(EncodeBoxes(allocator, bytes));
    SparseVolumeTextureSource source(allocator);
    const auto damaged = [&](Span<const uint8> view) noexcept {
        return DecodeSparseVolumeTextureSource(info, view, source).Error() ==
                   ErrorCode::CorruptData &&
               source.mips.IsEmpty();
    };
    for (const usize size : {usize{0}, HeaderBytes - 1, HeaderBytes, HeaderBytes + 5,
                             bytes.Size() / 2, bytes.Size() - 1}) {
        CHECK(damaged(bytes.View().Slice(0, size)));
    }

    // 번호는 오름차순인 여러 page다: 첫째를 둘째와 같게, 마지막을 표 밖으로 바꾼다.
    const usize pages = bytes[4];
    REQUIRE(pages >= 3 && bytes[5] == 0);
    struct Change {
        usize at;
        uint8 value;
    };

    const Change changes[] = {
        {0, 2},    {4, static_cast<uint8>(pages + 1)},    {4, static_cast<uint8>(pages - 1)},
        {7, 0xff}, {HeaderBytes, bytes[HeaderBytes + 4]}, {HeaderBytes + pages * 4 - 1, 0x80}};
    for (const Change& change : changes) {
        const uint8 before = bytes[change.at];
        REQUIRE(before != change.value);
        bytes[change.at] = change.value;
        CHECK(damaged(bytes.View()));
        bytes[change.at] = before;
    }

    // 형식이 다른 에셋 값으로는 크기가 맞지 않는다.
    SparseVolumeTextureCreateInfo other = info;
    other.formatB = PixelFormat::R16Float;
    CHECK(DecodeSparseVolumeTextureSource(other, bytes.View(), source).Error() ==
          ErrorCode::CorruptData);
    REQUIRE(bytes.TryPushBack(0));
    CHECK(damaged(bytes.View()));

    // page table은 축마다 2의 거듭제곱이라 AABB 밖 자리가 있다(여기서는 축마다 3 → 4). 그 자리의
    // page는 표 안이어도 손상이다.
    for (int32 axis = 0; axis < 3; ++axis) {
        SparseVolumeTextureCreateInfo narrow;
        narrow.aabbMax = IntVec3(axis == 0 ? 40 : 1, axis == 1 ? 40 : 1, axis == 2 ? 40 : 1);
        narrow.formatA = PixelFormat::R8Unorm;
        SparseVolumeTextureSourceWriter writer(allocator);
        REQUIRE(writer.Begin(narrow));
        REQUIRE(writer.Write(IntVec3(axis == 0 ? 39 : 0, axis == 1 ? 39 : 0, axis == 2 ? 39 : 0), 0,
                             0, 1.0f));
        REQUIRE(writer.Encode(bytes) && bytes[HeaderBytes] == 2);
        CHECK(DecodeSparseVolumeTextureSource(narrow, bytes.View(), source));
        bytes[HeaderBytes] = 3;
        CHECK(DecodeSparseVolumeTextureSource(narrow, bytes.View(), source).Error() ==
              ErrorCode::CorruptData);
    }
}

// page의 byte 합이 상한을 넘는 쓰기는 메모리를 잡기 전에 끝난다. 있던 page에는 계속 쓴다.
TEST(SparseVolumeSourceData_ByteLimit) {
    SystemAllocator allocator;
    SparseVolumeTextureCreateInfo info;
    info.aabbMax = IntVec3(64, 16, 16);
    info.formatA = PixelFormat::R8Unorm;
    info.formatB = PixelFormat::RG8Unorm;
    constexpr uint64 PageBytes = SparseVolumePageVoxels * 3;
    SparseVolumeTextureSourceWriter writer(allocator, 2 * PageBytes);
    REQUIRE(writer.Begin(info));
    CHECK(writer.Write(IntVec3(0, 0, 0), 0, 0, 1.0f) &&
          writer.Write(IntVec3(16, 0, 0), 1, 0, 1.0f));
    CHECK(writer.Write(IntVec3(32, 0, 0), 0, 0, 1.0f).Error() == ErrorCode::CapacityExceeded);
    CHECK(writer.Fill(IntVec3(48, 0, 0), IntVec3(64, 1, 1), 0, 0, 1.0f).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(writer.PageCount() == 2 && writer.Write(IntVec3(17, 0, 0), 0, 0, 1.0f));
}

// 입력 오류다. 실패한 쓰기는 앞 내용을 바꾸지 않는다.
TEST(SparseVolumeSourceData_InvalidInput) {
    SystemAllocator allocator;
    SparseVolumeTextureSourceWriter writer(allocator);
    CHECK(writer.Write(IntVec3(), 0, 0, 1.0f).Error() == ErrorCode::InvalidArgument);
    SparseVolumeTextureCreateInfo info = TwoAttributes();
    info.formatB = PixelFormat::Unknown;
    info.fallbackB = Vec4();
    REQUIRE(writer.Begin(info));
    const IntVec3 inside = info.aabbMin;
    const IntVec3 last(info.aabbMax.x - 1, info.aabbMax.y - 1, info.aabbMax.z - 1);
    struct Bad {
        IntVec3 at;
        int32 attribute;
        int32 component;
    };

    const Bad cases[] = {{inside, 1, 0},
                         {inside, 2, 0},
                         {inside, -1, 0},
                         {inside, 0, 4},
                         {inside, 0, -1},
                         {info.aabbMax, 0, 0},
                         {IntVec3(inside.x - 1, inside.y, inside.z), 0, 0},
                         {IntVec3(inside.x, last.y + 1, inside.z), 0, 0},
                         {IntVec3(inside.x, inside.y, -1), 0, 0}};
    for (const Bad& bad : cases) {
        CHECK(writer.Write(bad.at, bad.attribute, bad.component, 1.0f).Error() ==
              ErrorCode::InvalidArgument);
        const IntVec3 end(bad.at.x + 1, bad.at.y + 1, bad.at.z + 1);
        CHECK(writer.Fill(bad.at, end, bad.attribute, bad.component, 1.0f).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(writer.Fill(inside, IntVec3(last.x + 2, last.y, last.z), 0, 0, 1.0f).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(writer.Fill(inside, inside, 0, 0, 1.0f) && writer.PageCount() == 0);
    CHECK(writer.Write(last, 0, 0, 1.0f) && writer.PageCount() == 1);

    info.aabbMax = info.aabbMin;
    SparseVolumeTextureSource source(allocator);
    Array<uint8> bytes(allocator);
    CHECK(writer.Begin(info).Error() == ErrorCode::InvalidArgument);
    CHECK(DecodeSparseVolumeTextureSource(info, bytes.View(), source).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(EncodeSparseVolumeTextureSource(source, bytes).Error() == ErrorCode::InvalidArgument);
}

// 할당이 어디서 실패해도 OutOfMemory이고, 다시 하면 같은 결과다.
TEST(SparseVolumeSourceData_OutOfMemory) {
    SystemAllocator allocator;
    Array<uint8> expected(allocator);
    REQUIRE(EncodeBoxes(allocator, expected));
    test::NFailAllocator failing(allocator);
    bool finished = false;
    uint32 attempt = 0;
    while (!finished && ++attempt < 500) {
        SparseVolumeTextureSourceWriter writer(failing);
        SparseVolumeTextureSource source(failing);
        Array<uint8> bytes(failing);
        failing.FailOnAttempt(attempt);
        Result<void> done = writer.Begin(TwoAttributes());
        done = done ? WriteBoxes(writer, Boxes, true, false) : rocks::Move(done);
        done = done ? writer.Encode(bytes) : rocks::Move(done);
        done = done ? DecodeSparseVolumeTextureSource(TwoAttributes(), bytes.View(), source)
                    : rocks::Move(done);
        failing.DisableFailure();
        finished = static_cast<bool>(done);
        CHECK(finished ? SameBytes(bytes, expected) : done.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished && attempt > 5);
}

// 에셋의 볼륨 해상도는 모든 프레임 최대이고 mip 수는 합집합 AABB의 전체 사슬이다.
TEST(SparseVolumeSourceData_DescribeFrames) {
    SparseVolumeTextureSourceFrame frames[2];
    frames[0].aabbMin = IntVec3(10, 0, 5);
    frames[0].aabbMax = IntVec3(20, 30, 6);
    frames[1].aabbMin = IntVec3(0, 40, 5);
    frames[1].aabbMax = IntVec3(5, 100, 9);
    const SparseVolumeTextureSourceSize size = DescribeSparseVolumeTextureSource(frames);
    CHECK(size.volumeResolution == IntVec3(20, 100, 9) &&
          size.mipCount == SparseVolumeTextureMipCount(IntVec3(0, 0, 5), IntVec3(20, 100, 9)));
    const SparseVolumeTextureSourceSize none = DescribeSparseVolumeTextureSource({});
    CHECK(none.volumeResolution == IntVec3() && none.mipCount == 0);
}

} // namespace sparse_volume_texture_source_data_tests_file
