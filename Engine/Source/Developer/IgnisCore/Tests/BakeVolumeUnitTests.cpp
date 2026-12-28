// 볼륨 벽돌 단위의 시험(Docs/Design/Ignis 14.18.6·14.18.10절): 단위 목록, 표본 수, 표본을 뽑을 벽돌
// 고르기, 나무의 해시, 단위 파일의 왕복·손상·거절을 본다.
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Backend/BakeVolumeUnitFile.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>
#include <IgnisCore/Volume/BakeVolumeSampler.h>
#include <IgnisCore/Volume/BakeVolumeSelection.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "BakeFileTestScene.h"

namespace rocks::ignis::test::bake_volume_unit_tests_file {

namespace {

constexpr uint32 Samples = 40;

Vec3 RandomVector(RandomStream& random) noexcept {
    const float x = random.NextFloatInRange(-4.0f, 4.0f);
    const float y = random.NextFloatInRange(-4.0f, 4.0f);
    const float z = random.NextFloatInRange(-4.0f, 4.0f);
    return Vec3(x, y, z);
}

// 벽돌 하나짜리 단위와 그 헤더다. 점마다 값이 다르다.
class VolumeUnitFixture {
public:
    explicit VolumeUnitFixture(Allocator& allocator) noexcept : data_(allocator) {
        BakeWorkUnit unit;
        unit.index = 9;
        unit.allocation = BakeNoIndex;
        unit.kind = BakeWorkUnitKind::VolumeBricks;
        unit.firstBrick = 128;
        unit.brickCount = 1;
        auto made = BakeVolumeUnitData::TryMake(unit, allocator);
        CHECK(made);
        data_ = static_cast<BakeVolumeUnitData&&>(made.Value());
        RandomStream random(5);
        for (BakeVolumeAccumulator& point : data_.points) {
            for (BakeVolumeHemisphere& hemisphere : point.hemispheres) {
                for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
                    hemisphere.direct.coefficients[index] = RandomVector(random);
                    hemisphere.gathered.coefficients[index] = RandomVector(random);
                }

                hemisphere.skyVisibility = RandomVector(random);
                hemisphere.rejectedCount = random.NextUInt32Below(3);
                hemisphere.sampleCount = Samples - hemisphere.rejectedCount;
                hemisphere.backfaceCount = random.NextUInt32Below(hemisphere.sampleCount + 1);
            }

            point.shadowSampleCount = BakeVolumeShadowSamples;
            point.shadowOpenCount = random.NextUInt32Below(BakeVolumeShadowSamples + 1);
            point.overflowRays = random.NextUInt32Below(4);
        }

        header_.sceneRevision.bytes[3] = 9;
        header_.backendVersion = 2;
        header_.unit = unit;
        header_.hemispheres = BakeVolumeHemisphereCount;
        header_.targetSamples = Samples;
        header_.volumeTree.bytes[4] = 17;
    }

    BakeVolumeUnitData& Data() noexcept {
        return data_;
    }

    BakeUnitFileHeader& Header() noexcept {
        return header_;
    }

    // 파일에 담는 값이 bit까지 같은지다.
    bool Holds(const BakeVolumeUnitData& other) const noexcept {
        if (other.unit != data_.unit || other.points.Size() != data_.points.Size()) {
            return false;
        }

        for (usize index = 0; index < other.points.Size(); ++index) {
            const BakeVolumeAccumulator& left = other.points[index];
            const BakeVolumeAccumulator& right = data_.points[index];
            if (platform::MemoryCompare(left.hemispheres, right.hemispheres,
                                        sizeof(left.hemispheres)) != 0 ||
                left.shadowSampleCount != right.shadowSampleCount ||
                left.shadowOpenCount != right.shadowOpenCount) {
                return false;
            }
        }

        return true;
    }

private:
    BakeVolumeUnitData data_;
    BakeUnitFileHeader header_;
};

// 무작위 단계 0 벽돌이 있는 나무다. 단계 2와 1은 칸을 모두 채운다.
BakeVolumeTree RandomTree(RandomStream& random, uint32 levels, Allocator& allocator) noexcept {
    BakeVolumeTree tree(allocator);
    tree.grid.topBricks = IntVec3(2, 1, 2);
    tree.grid.cellSize = 50.0;
    const IntVec3 cells = tree.grid.IndexCells();
    for (uint32 step = BakeVolumeStepCount; step-- > 0;) {
        const int32 stride = BakeVolumeBrickCells(step);
        for (int32 z = 0; z < cells.z; z += stride) {
            for (int32 y = 0; y < cells.y; y += stride) {
                for (int32 x = 0; x < cells.x; x += stride) {
                    if (step == 0 && random.NextUInt32Below(150) != 0) {
                        continue;
                    }

                    BakeVolumeBrick brick;
                    brick.cell = IntVec3(x, y, z);
                    brick.step = step;
                    brick.level = step == 0 ? random.NextUInt32Below(levels) : 0;
                    CHECK(static_cast<bool>(tree.bricks.TryPushBack(brick)));
                }
            }
        }
    }

    return tree;
}

int32 CellDistance(const IntVec3& a, const IntVec3& b) noexcept {
    const IntVec3 offset = a - b;
    return math::Max(math::Max(math::Abs(offset.x), math::Abs(offset.y)), math::Abs(offset.z));
}

bool Contains(Span<const uint32> values, uint32 value) noexcept {
    for (const uint32 item : values) {
        if (item == value) {
            return true;
        }
    }

    return false;
}

} // namespace

// 벽돌 64개씩이고 앞 종류의 단위는 그대로다.
TEST(BakeWorkUnits_VolumeUnitsComeLast) {
    SystemAllocator allocator;
    BakeFileTestScene scene(2, 1, allocator);
    scene.UseStationaryPanel();
    REQUIRE(scene.IsReady());
    auto none = ListBakeWorkUnits(scene.Scene(), 0, allocator);
    auto units = ListBakeWorkUnits(scene.Scene(), 2 * BakeBricksPerUnit + 3, allocator);
    REQUIRE((none && units));
    const usize first = none.Value().Size();
    REQUIRE(units.Value().Size() == first + 3);
    for (usize index = 0; index < first; ++index) {
        CHECK(none.Value()[index].kind != BakeWorkUnitKind::VolumeBricks);
        CHECK(units.Value()[index] == none.Value()[index]);
    }

    for (uint32 volume = 0; volume < 3; ++volume) {
        const BakeWorkUnit& unit = units.Value()[first + volume];
        CHECK(unit.index == first + volume);
        CHECK(unit.kind == BakeWorkUnitKind::VolumeBricks);
        CHECK((unit.allocation == BakeNoIndex && unit.light == BakeNoIndex));
        CHECK(unit.rect == BakeTexelRect{});
        CHECK(unit.firstBrick == volume * BakeBricksPerUnit);
        CHECK(unit.brickCount == (volume == 2 ? 3 : BakeBricksPerUnit));
    }

    // 꼭 나누어떨어지면 빈 단위가 없다.
    auto exact = ListBakeWorkUnits(scene.Scene(), BakeBricksPerUnit, allocator);
    REQUIRE(exact);
    CHECK(exact.Value().Size() == first + 1);
}

TEST(BakeVolumeSamples_FollowQualityAndMultiplier) {
    BakeSceneSettings settings;
    settings.giSamples = 100;
    settings.volumeLightmapQualityMultiplier = 0.0f;
    const LightBakeQuality qualities[] = {LightBakeQuality::Preview, LightBakeQuality::Medium,
                                          LightBakeQuality::High, LightBakeQuality::Production};
    const uint32 multipliers[] = {2, 4, 4, 8};
    for (uint32 index = 0; index < 4; ++index) {
        settings.quality = qualities[index];
        CHECK(BakeVolumeSamples(settings) == BakeTargetSamples(settings) * multipliers[index]);
    }

    settings.giSamples = 5;
    settings.volumeLightmapQualityMultiplier = 0.5f;
    CHECK(BakeVolumeSamples(settings) == 3);
    settings.volumeLightmapQualityMultiplier = 0.001f;
    CHECK(BakeVolumeSamples(settings) == 1);
    settings.giSamples = NumericLimits<int32>::Max();
    settings.volumeLightmapQualityMultiplier = 16.0f;
    CHECK(BakeVolumeSamples(settings) == static_cast<uint32>(NumericLimits<int32>::Max()));
}

// 구울 Level의 벽돌에서 축마다 여섯 칸 안의 것만 고른다. 모든 쌍을 본 답과 견준다.
TEST(BakeVolumeSelection_MatchesAllPairs) {
    SystemAllocator allocator;
    constexpr uint32 Levels = 5;
    RandomStream random(11);
    for (uint32 round = 0; round < 6; ++round) {
        const BakeVolumeTree tree = RandomTree(random, Levels, allocator);
        const uint32 picks[] = {round % Levels, Levels + 3};
        const Span<const uint32> baked(picks, 1 + round % 2);
        auto selected = SelectBakeVolumeBricks(tree, baked, allocator);
        REQUIRE(selected);
        uint32 count = 0;
        uint32 skipped = 0;
        for (uint32 index = 0; index < tree.bricks.Size(); ++index) {
            const BakeVolumeBrick& brick = tree.bricks[index];
            bool isNear = brick.step != 0;
            for (const BakeVolumeBrick& other : tree.bricks) {
                isNear = isNear || (other.step == 0 && other.level == picks[0] &&
                                    CellDistance(other.cell, brick.cell) <= 6);
            }

            count += isNear ? 1 : 0;
            skipped += isNear ? 0 : 1;
            CHECK(Contains(selected.Value().View(), index) == isNear);
        }

        CHECK(count == selected.Value().Size());
        CHECK(skipped > 0);
        for (usize index = 1; index < selected.Value().Size(); ++index) {
            CHECK(selected.Value()[index - 1] < selected.Value()[index]);
        }
    }
}

TEST(BakeVolumeSelection_WholeAndEmptySets) {
    SystemAllocator allocator;
    RandomStream random(3);
    const BakeVolumeTree tree = RandomTree(random, 2, allocator);
    const uint32 all[] = {0, 1};
    auto whole = SelectBakeVolumeBricks(tree, all, allocator);
    REQUIRE(whole);
    CHECK(whole.Value().Size() == tree.bricks.Size());

    // 구울 Level에 벽돌이 없으면 거친 단계만 남는다.
    auto coarse = SelectBakeVolumeBricks(tree, {}, allocator);
    REQUIRE(coarse);
    CHECK(coarse.Value().Size() < tree.bricks.Size());
    for (const uint32 index : coarse.Value()) {
        CHECK(tree.bricks[index].step != 0);
    }

    auto none = SelectBakeVolumeBricks(BakeVolumeTree(allocator), all, allocator);
    REQUIRE(none);
    CHECK(none.Value().IsEmpty());
}

// 격자, 벽돌의 자리·단계·주인, 고른 벽돌 가운데 하나만 달라도 해시가 다르다.
TEST(BakeVolumeTreeHash_CoversEveryInput) {
    SystemAllocator allocator;
    RandomStream random(8);
    BakeVolumeTree tree = RandomTree(random, 3, allocator);
    uint32 picks[] = {0, 4};
    const ContentHash original = HashBakeVolumeTree(tree, picks);
    CHECK(HashBakeVolumeTree(tree, picks) == original);

    const auto differs = [&](auto change) noexcept {
        const BakeVolumeGrid grid = tree.grid;
        const BakeVolumeBrick brick = tree.bricks[2];
        change();
        const bool isDifferent = HashBakeVolumeTree(tree, picks) != original;
        tree.grid = grid;
        tree.bricks[2] = brick;
        return isDifferent;
    };

    CHECK(differs([&]() noexcept { ++tree.grid.first.x; }));
    CHECK(differs([&]() noexcept { ++tree.grid.first.z; }));
    CHECK(differs([&]() noexcept { tree.grid.minimum.y += 1.0e-9; }));
    CHECK(differs([&]() noexcept { tree.grid.cellSize *= 2.0; }));
    CHECK(differs([&]() noexcept { ++tree.grid.topBricks.y; }));
    CHECK(differs([&]() noexcept { ++tree.bricks[2].cell.z; }));
    CHECK(differs([&]() noexcept { tree.bricks[2].step = 0; }));
    CHECK(differs([&]() noexcept { ++tree.bricks[2].level; }));
    CHECK(HashBakeVolumeTree(tree, picks) == original);
    picks[1] = 5;
    CHECK(HashBakeVolumeTree(tree, picks) != original);
    CHECK(HashBakeVolumeTree(tree, Span<const uint32>(picks, 1)) != original);
}

TEST(BakeVolumeUnitFile_RoundTripIsExact) {
    SystemAllocator allocator;
    VolumeUnitFixture fixture(allocator);
    Array<uint8> bytes(allocator);
    auto written = WriteBakeVolumeUnitFile(fixture.Header(), fixture.Data(), bytes);
    REQUIRE(written);
    auto hash = ReadBakeUnitFileHash(bytes.View());
    REQUIRE(hash);
    CHECK(hash.Value() == written.Value());
    auto header = ReadBakeUnitFileHeader(bytes.View());
    REQUIRE(header);
    CHECK(header.Value().FindMismatch(fixture.Header()) == BakeUnitFileField::None);
    CHECK(header.Value().volumeTree == fixture.Header().volumeTree);

    auto file = ReadBakeVolumeUnitFile(bytes.View(), allocator);
    REQUIRE(file);
    CHECK(file.Value().hash == written.Value());
    CHECK(fixture.Holds(file.Value().data));
    const BakeSampleTotals totals = fixture.Data().SumSamples();
    CHECK(totals.finishedSamples ==
          uint64{BakeVolumeBrickPoints} * BakeVolumeHemisphereCount * Samples);
    CHECK((totals.rejectedSamples > 0 && totals.overflowRays > 0));
    CHECK(file.Value().totals == totals);

    // 다른 종류의 파일로는 읽지 않는다.
    CHECK(ReadBakeUnitFile(bytes.View(), allocator).Error() == ErrorCode::CorruptData);

    Array<uint8> again(allocator);
    REQUIRE(WriteBakeVolumeUnitFile(fixture.Header(), fixture.Data(), again));
    REQUIRE(again.Size() == bytes.Size());
    CHECK(platform::MemoryCompare(again.Data(), bytes.Data(), bytes.Size()) == 0);
}

TEST(BakeVolumeUnitFile_DamagedBytesAreFound) {
    SystemAllocator allocator;
    VolumeUnitFixture fixture(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakeVolumeUnitFile(fixture.Header(), fixture.Data(), bytes));
    // 헤더는 모두, 본문은 띄엄띄엄 본다.
    constexpr usize BodyStride = 37;
    for (usize index = 0; index < bytes.Size();
         index += index < BakeUnitFileMinBytes ? 1 : BodyStride) {
        bytes[index] ^= 0x10;
        auto read = ReadBakeVolumeUnitFile(bytes.View(), allocator);
        // zstd frame에는 뜻이 없는 bit가 있어 읽힐 수 있다. 그때도 내용은 같아야 한다.
        const bool isHarmless =
            read && fixture.Holds(read.Value().data) &&
            read.Value().header.FindMismatch(fixture.Header()) == BakeUnitFileField::None;
        CHECK((!read || isHarmless));
        bytes[index] ^= 0x10;
        CHECK(!ReadBakeVolumeUnitFile(bytes.View().Slice(0, index), allocator));
    }

    bytes[sizeof(BakeUnitFileMagic)] = BakeUnitFileFormatVersion + 1;
    CHECK(ReadBakeVolumeUnitFile(bytes.View(), allocator).Error() == ErrorCode::Unsupported);
}

TEST(BakeVolumeUnitFile_WriteRejectsWrongData) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    const auto isRejected = [&](auto change) noexcept {
        VolumeUnitFixture fixture(allocator);
        change(fixture);
        const auto written = WriteBakeVolumeUnitFile(fixture.Header(), fixture.Data(), bytes);
        return written.Error() == ErrorCode::InvalidArgument && bytes.IsEmpty();
    };
    using Fixture = VolumeUnitFixture;
    CHECK(isRejected([](Fixture& unit) noexcept { ++unit.Header().unit.index; }));
    CHECK(isRejected([](Fixture& unit) noexcept { ++unit.Header().targetSamples; }));
    CHECK(isRejected([](Fixture& unit) noexcept { unit.Header().hemispheres = 1; }));
    CHECK(isRejected([](Fixture& unit) noexcept { (void)unit.Data().points.TryPopBack(); }));
    CHECK(isRejected(
        [](Fixture& unit) noexcept { --unit.Data().points[7].hemispheres[1].sampleCount; }));
    CHECK(isRejected([](Fixture& unit) noexcept {
        BakeVolumeHemisphere& hemisphere = unit.Data().points[0].hemispheres[0];
        hemisphere.backfaceCount = hemisphere.sampleCount + 1;
    }));
    CHECK(isRejected([](Fixture& unit) noexcept { unit.Data().points[3].shadowSampleCount = 4; }));
    CHECK(isRejected([](Fixture& unit) noexcept {
        unit.Data().points[3].shadowOpenCount = BakeVolumeShadowSamples + 1;
    }));

    // 단위의 값이 볼륨 단위답지 않다.
    const auto isUnitRejected = [&](auto change) noexcept {
        return isRejected([&](Fixture& unit) noexcept {
            change(unit.Header().unit);
            unit.Data().unit = unit.Header().unit;
        });
    };
    CHECK(isUnitRejected([](BakeWorkUnit& unit) noexcept { unit.allocation = 0; }));
    CHECK(isUnitRejected([](BakeWorkUnit& unit) noexcept { unit.light = 0; }));
    CHECK(isUnitRejected([](BakeWorkUnit& unit) noexcept { unit.rect.width = 1; }));
    CHECK(isUnitRejected([](BakeWorkUnit& unit) noexcept { unit.brickCount = 0; }));
    CHECK(isUnitRejected(
        [](BakeWorkUnit& unit) noexcept { unit.brickCount = BakeBricksPerUnit + 1; }));
    CHECK(isUnitRejected(
        [](BakeWorkUnit& unit) noexcept { unit.firstBrick = NumericLimits<uint32>::Max(); }));
    CHECK(isUnitRejected(
        [](BakeWorkUnit& unit) noexcept { unit.kind = BakeWorkUnitKind::ShadowDepthMap; }));
}

} // namespace rocks::ignis::test::bake_volume_unit_tests_file
