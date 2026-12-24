// 볼륨 파일(final/volume.rigv)의 시험(Docs/Design/Ignis 14.18.7·14.18.10절): 왕복, 헤더의 칸마다
// 다른 해시, 손상과 잘림, 규칙에 어긋난 벽돌을 본다.
#include "BakeSerialSplitter.h"
#include "BakeVolumeTestTree.h"

#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Volume/BakedVolumeFile.h>
#include <IgnisCore/Volume/FinishBakeVolume.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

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
    return left.key == right.key && left.minimum == right.minimum &&
           left.cellSize == right.cellSize && left.indexCells == right.indexCells &&
           left.hasSkyLayer == right.hasSkyLayer && left.bricks == right.bricks &&
           left.texels == right.texels && left.invalidSamples == right.invalidSamples &&
           left.buriedBricks == right.buriedBricks && left.trimmedBricks == right.trimmedBricks;
}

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
        [](BakedVolume& baked) noexcept { baked.minimum.x += 1.0; },
        [](BakedVolume& baked) noexcept { baked.minimum.y += 1.0; },
        [](BakedVolume& baked) noexcept { baked.minimum.z += 1.0; },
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

// 읽는 쪽이 기대는 규칙에 어긋난 볼륨은 쓰지 않는다. 읽을 때도 같은 검사를 한다.
TEST(BakedVolumeFile_RejectsBrokenVolumes) {
    SystemAllocator allocator;
    using Change = void (*)(BakedVolume&) noexcept;
    const Change changes[] = {
        [](BakedVolume& baked) noexcept { baked.indexCells.x = 0; },
        [](BakedVolume& baked) noexcept { baked.indexCells.x = 24; },
        [](BakedVolume& baked) noexcept { baked.indexCells = IntVec3(1024, 1024, 1024); },
        [](BakedVolume& baked) noexcept { baked.cellSize = 0.0; },
        [](BakedVolume& baked) noexcept {
            baked.minimum.y = platform::PlatformMath::Infinity<float>();
        },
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
