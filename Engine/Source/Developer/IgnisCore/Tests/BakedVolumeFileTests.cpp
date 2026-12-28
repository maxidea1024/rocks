// 볼륨 파일(final/volume.rigv)의 시험(Docs/Design/Ignis 14.18.7·14.18.10절): 왕복, 헤더의 칸마다
// 다른 해시, 손상과 잘림, 규칙에 어긋난 벽돌을 본다.
#include "BakeSerialSplitter.h"
#include "BakeVolumeTestTree.h"

#include <Base/NumericLimits.h>
#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Volume/FinishBakeVolume.h>
#include <Platform/Memory.h>

namespace rocks::ignis::test::baked_volume_file_tests_file {

namespace {

// 무작위 나무와 값을 후처리한 볼륨이다.
class VolumeFixture {
public:
    VolumeFixture(bool hasSkyLayer, Allocator& allocator) noexcept : baked(allocator) {
        RandomStream random(31);
        BakeVolumeTestTree tree(IntVec3(1, 2, 1), allocator);
        tree.AddRandom(random);
        BakeVolumeField field(allocator);
        CHECK(tree.Prepare(field));
        for (uint32 brick = 0; brick < field.Bricks().Size(); ++brick) {
            for (uint32 point = 0; point < BakeVolumeBrickPoints; ++point) {
                VolumeLightmapSample sample;
                for (Vec3& coefficient : sample.shCoefficients) {
                    const float r = random.NextFloat01();
                    const float g = random.NextFloat01();
                    const float b = random.NextFloat01();
                    coefficient = Vec3(r, g, b);
                }

                sample.skyBentNormal = sample.shCoefficients[4];
                sample.directionalLightShadowing = random.NextFloat01();
                field.SetSample(brick, point, sample);
                field.SetValid(brick, point);
            }
        }

        BakeSerialSplitter splitter;
        auto finished = FinishBakeVolume(field, hasSkyLayer, splitter);
        CHECK(finished);
        baked = static_cast<BakedVolume&&>(finished.Value());
        baked.key.sceneRevision.bytes[3] = 7;
        baked.key.postProcessVersion = 9;
        baked.key.units.bytes[5] = 11;
        baked.invalidSamples = 13;
        baked.buriedBricks = 17;
        baked.trimmedBricks = 19;
    }

    BakedVolume baked;
};

bool SameVolume(const BakedVolume& left, const BakedVolume& right) noexcept {
    return left.key == right.key && left.first == right.first && left.cellSize == right.cellSize &&
           left.indexCells == right.indexCells && left.hasSkyLayer == right.hasSkyLayer &&
           left.bricks == right.bricks && left.texels == right.texels &&
           left.invalidSamples == right.invalidSamples && left.buriedBricks == right.buriedBricks &&
           left.trimmedBricks == right.trimmedBricks;
}

// 풀어 놓은 파일이다. 내용을 고친 뒤 해시를 맞춰 다시 쓴다.
struct RewrittenFile {
    static constexpr usize HeaderBytes = 160;
    static constexpr usize BodyBytesAt = HeaderBytes - 2 * sizeof(uint64);

    RewrittenFile(Span<const uint8> bytes, Allocator& allocator) noexcept
        : header(allocator), body(allocator) {
        CHECK(header.TryAppend(bytes.Slice(0, HeaderBytes)));
        uint64 bodyBytes = 0;
        platform::MemoryCopy(&bodyBytes, bytes.Data() + BodyBytesAt, sizeof(bodyBytes));
        CHECK(body.TryResize(static_cast<usize>(bodyBytes)));
        const Span<const uint8> packed =
            bytes.Slice(HeaderBytes, bytes.Size() - HeaderBytes - ContentHash::Bytes);
        CHECK(TryDecompress(CompressionFormat::Zstd, packed, Span<uint8>(body.Data(), body.Size()),
                            allocator));
    }

    bool Write(Array<uint8>& out) const noexcept {
        auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, 3);
        Array<uint8> packed(out.GetAllocator());
        if (!settings || !TryCompressAppend(settings.Value(), body.View(), packed)) {
            return false;
        }

        const uint64 packedBytes = packed.Size();
        ContentHasher hasher;
        hasher.Update(header.View().Slice(0, HeaderBytes - sizeof(packedBytes)));
        hasher.Update(body.View());
        const ContentHash hash = hasher.Finish();
        if (!out.TryAppend(header.View()) || !out.TryAppend(packed.View()) ||
            !out.TryAppend(Span<const uint8>(hash.bytes))) {
            return false;
        }

        platform::MemoryCopy(out.Data() + HeaderBytes - sizeof(packedBytes), &packedBytes,
                             sizeof(packedBytes));
        return true;
    }

    Array<uint8> header;
    Array<uint8> body;
};

} // namespace

TEST(BakedVolumeFile_RoundTripIsExact) {
    SystemAllocator allocator;
    const bool layers[] = {true, false};
    for (const bool hasSkyLayer : layers) {
        const VolumeFixture fixture(hasSkyLayer, allocator);
        const BakedVolume& baked = fixture.baked;
        const auto count = static_cast<uint32>(baked.bricks.Size());
        REQUIRE(count > 2 + 8);
        Array<uint8> bytes(allocator);
        auto hash = WriteBakedVolumeFile(baked, bytes);
        REQUIRE(hash);
        CHECK(bytes.Size() <= MaxBakedVolumeFileBytes(count));
        auto key = ReadBakedVolumeKey(bytes.View());
        CHECK((key && key.Value() == baked.key));
        auto tail = ReadBakeUnitFileHash(bytes.View());
        CHECK((tail && tail.Value() == hash.Value()));
        auto file = ReadBakedVolumeFile(bytes.View(), count, allocator);
        REQUIRE(file);
        CHECK(file.Value().hash == hash.Value());
        CHECK(SameVolume(file.Value().baked, baked));
        CHECK(ReadBakedVolumeFile(bytes.View(), count - 1, allocator).Error() ==
              ErrorCode::CorruptData);
    }
}

// 헤더의 어느 칸이 달라도 해시가 다르다.
TEST(BakedVolumeFile_HashCoversEveryField) {
    SystemAllocator allocator;
    VolumeFixture fixture(true, allocator);
    using Change = void (*)(BakedVolume&) noexcept;
    const Change changes[] = {
        [](BakedVolume&) noexcept {},
        [](BakedVolume& baked) noexcept { baked.key.sceneRevision.bytes[0] ^= 1; },
        [](BakedVolume& baked) noexcept { ++baked.key.postProcessVersion; },
        [](BakedVolume& baked) noexcept { baked.key.units.bytes[31] ^= 1; },
        [](BakedVolume& baked) noexcept { ++baked.first.x; },
        [](BakedVolume& baked) noexcept { ++baked.first.y; },
        [](BakedVolume& baked) noexcept { ++baked.first.z; },
        [](BakedVolume& baked) noexcept { baked.cellSize *= 2.0; },
        [](BakedVolume& baked) noexcept { ++baked.invalidSamples; },
        [](BakedVolume& baked) noexcept { ++baked.buriedBricks; },
        [](BakedVolume& baked) noexcept { ++baked.trimmedBricks; },
        [](BakedVolume& baked) noexcept { baked.hasSkyLayer = false; },
        [](BakedVolume& baked) noexcept { baked.bricks[baked.bricks.Size() - 1].level = 3; },
        [](BakedVolume& baked) noexcept { baked.texels[7].ambient.bits ^= 1; },
        [](BakedVolume& baked) noexcept { baked.texels[7].shCoefficients[5].a ^= 1; },
        [](BakedVolume& baked) noexcept { baked.texels[7].skyBentNormal.b ^= 1; },
        [](BakedVolume& baked) noexcept { baked.texels[7].directionalLightShadowing ^= 1; }};
    Array<ContentHash> hashes(allocator);
    for (const Change change : changes) {
        VolumeFixture changed(true, allocator);
        change(changed.baked);
        Array<uint8> bytes(allocator);
        auto hash = WriteBakedVolumeFile(changed.baked, bytes);
        REQUIRE(hash);
        for (const ContentHash& other : hashes) {
            CHECK(other != hash.Value());
        }

        REQUIRE(hashes.TryPushBack(hash.Value()));
    }
}

TEST(BakedVolumeFile_DamagedBytesAreFound) {
    SystemAllocator allocator;
    const VolumeFixture fixture(true, allocator);
    const auto count = static_cast<uint32>(fixture.baked.bricks.Size());
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakedVolumeFile(fixture.baked, bytes));
    constexpr usize HeaderBytes = 160;
    constexpr usize VersionAt = 4;
    for (usize at = 0; at < bytes.Size(); at += at < HeaderBytes ? 1 : 997) {
        bytes[at] ^= 1;
        const ErrorCode expected = at >= VersionAt && at < VersionAt + sizeof(uint32)
                                       ? ErrorCode::Unsupported
                                       : ErrorCode::CorruptData;
        auto file = ReadBakedVolumeFile(bytes.View(), count, allocator);
        CHECK((!file && file.Error() == expected));
        bytes[at] ^= 1;
    }

    const usize sizes[] = {
        0, 3, 159, BakedVolumeFileMinBytes - 1, BakedVolumeFileMinBytes, bytes.Size() - 1};
    for (const usize size : sizes) {
        auto file = ReadBakedVolumeFile(bytes.View().Slice(0, size), count, allocator);
        CHECK((!file && file.Error() == ErrorCode::CorruptData));
    }

    CHECK(ReadBakedVolumeFile(bytes.View(), count, allocator));
}

// 해시까지 맞게 다시 쓴 파일이라도 규칙에 어긋나면 읽지 않는다.
TEST(BakedVolumeFile_ReaderChecksTheRules) {
    SystemAllocator allocator;
    const VolumeFixture fixture(true, allocator);
    const auto count = static_cast<uint32>(fixture.baked.bricks.Size());
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakedVolumeFile(fixture.baked, bytes));
    const auto isRejected = [&](auto&& change) noexcept {
        RewrittenFile file(bytes.View(), allocator);
        change(file);
        Array<uint8> changed(allocator);
        CHECK(file.Write(changed));
        auto read = ReadBakedVolumeFile(changed.View(), count, allocator);
        return !read && read.Error() == ErrorCode::CorruptData;
    };
    CHECK(!isRejected([](RewrittenFile&) noexcept {}));

    // 헤더의 첫 표본점(76), 표본 간격(100), 색인 칸 수(108), 하늘 층(120)이다.
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.header[76 + 7] = 0x7f; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.header[100 + 7] ^= 0x80; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.header[108] ^= 0x10; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.header[108] ^= 1; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.header[120] = 2; }));

    // 본문 첫 벽돌의 단계(0), 칸(4), Level(16), 첫 texel의 ambient(20)다.
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.body[0] = 1; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.body[0] = 3; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.body[4] = 1; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.body[4] = 16; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept { file.body[16] = 1; }));
    CHECK(isRejected([](RewrittenFile& file) noexcept {
        for (usize at = 20; at < 24; ++at) {
            file.body[at] = 0xff;
        }
    }));
}

// 읽는 쪽이 기대는 규칙에 어긋난 볼륨은 쓰지 않는다.
TEST(BakedVolumeFile_RejectsBrokenVolumes) {
    SystemAllocator allocator;
    using Change = void (*)(BakedVolume&) noexcept;
    const Change changes[] = {
        [](BakedVolume& baked) noexcept { baked.indexCells.x = 0; },
        [](BakedVolume& baked) noexcept { baked.indexCells.x = 24; },
        [](BakedVolume& baked) noexcept { baked.indexCells = IntVec3(1024, 1024, 1024); },
        [](BakedVolume& baked) noexcept { baked.cellSize = 0.0; },
        [](BakedVolume& baked) noexcept { baked.first.y = NumericLimits<int64>::Max(); },
        [](BakedVolume& baked) noexcept { baked.bricks[2].step = BakeVolumeStepCount; },
        [](BakedVolume& baked) noexcept { baked.bricks[2].cell.x += 1; },
        [](BakedVolume& baked) noexcept { baked.bricks[2].cell.z = -4; },
        [](BakedVolume& baked) noexcept { baked.bricks[0].level = 1; },
        [](BakedVolume& baked) noexcept {
            baked.bricks[baked.bricks.Size() - 1].cell.y = baked.indexCells.y;
        },
        // 순서가 바뀌었거나 겹쳤다.
        [](BakedVolume& baked) noexcept { baked.bricks[1] = baked.bricks[0]; },
        // 가장 거친 벽돌이 하나 모자란다.
        [](BakedVolume& baked) noexcept {
            CHECK(baked.bricks.TryRemoveAt(0));
            CHECK(baked.texels.TryRemoveAt(0, BakedVolumeBrickTexels));
        },
        [](BakedVolume& baked) noexcept { CHECK(baked.texels.TryPopBack()); }};
    for (const Change change : changes) {
        VolumeFixture fixture(true, allocator);
        change(fixture.baked);
        Array<uint8> bytes(allocator);
        auto written = WriteBakedVolumeFile(fixture.baked, bytes);
        CHECK((!written && written.Error() == ErrorCode::InvalidArgument && bytes.IsEmpty()));
    }
}

} // namespace rocks::ignis::test::baked_volume_file_tests_file
