// 지형 머티리얼이 충돌을 바꾸는 값(TerrainCollisionMap)의 시험이다(Docs/Design/Terrain 4.7.7절):
// 만들기의 검사와 버리는 값, 해시, 편집 소스에 저장하고 읽기, component가 받는 값과 물리 머티리얼
// 참조.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Edit/TerrainEditDataFormat.h>
#include <Terrain/Grass/TerrainGrassMapFormat.h>
#include <TestSupport/Test.h>
#include <World/Physics/HeightfieldData.h>
#include <World/World.h>

#include "TerrainEditDataOlderVersion.h"
#include "TerrainGrassMapTestSupport.h"
#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_collision_map_tests_file {

namespace {

constexpr int32 MapQuads = 7;
constexpr usize MapVertices = 64;
constexpr AssetId MapRock{Guid{0x4d415031, 1}};
constexpr AssetId MapMud{Guid{0x4d415031, 2}};
// 편집 소스 형식의 자리다: 충돌 map 뒤에 오는 패치 수와 brush 결과 수, 충돌 map의 byte 수.
constexpr usize MapTailBytes = 8;
constexpr usize MapStageCountBytes = 4;
constexpr usize MapSizeBytes = 4;
// 충돌 map을 적기 전의 판이다.
constexpr uint8 MapEditVersionBefore = 5;

// 충돌 map의 입력이다. 처음에는 값이 없다.
struct MapInput {
    // 정점 vertex만 offset만큼 옮긴다. 나머지는 옮기지 않는다.
    bool Offset(usize vertex, int16 offset) noexcept {
        if (offsets.IsEmpty() && !offsets.TryResize(MapVertices)) {
            return false;
        }

        offsets[vertex] = offset;
        return true;
    }

    // 번호와 물리 머티리얼 둘(Rock, 기본 재질)을 둔다. 정점 vertex만 number이고 나머지는 0이다.
    bool Number(usize vertex, uint8 number) noexcept {
        if (numbers.IsEmpty() &&
            (!numbers.TryResize(MapVertices) || !materials.TryPushBack(MapRock) ||
             !materials.TryPushBack(AssetId{}))) {
            return false;
        }

        numbers[vertex] = number;
        return true;
    }

    // 입력을 옮겨 담아 만든다. 한 번만 부른다.
    Result<SharedPtr<const TerrainCollisionMap>> Make(int32 quads = MapQuads) noexcept {
        return TerrainCollisionMap::TryCreate(quads, Move(offsets), Move(numbers), Move(materials));
    }

    Array<int16> offsets{TerrainAllocator()};
    Array<uint8> numbers{TerrainAllocator()};
    Array<AssetId> materials{TerrainAllocator()};
};

// change가 채운 입력으로 만든 map의 해시다. 만들지 못했거나 null이면 0이다.
template <class Function>
ContentHash MapHashOf(const Function& change) noexcept {
    MapInput input;
    if (!change(input)) {
        return ContentHash{};
    }

    auto made = input.Make();
    return made && made.Value() ? made.Value()->Hash() : ContentHash{};
}

template <class Function>
ErrorCode MapErrorOf(const Function& change, int32 quads = MapQuads) noexcept {
    MapInput input;
    if (!change(input)) {
        return ErrorCode::OutOfMemory;
    }

    auto made = input.Make(quads);
    return made ? ErrorCode::None : made.Error();
}

// 빈 grass map과 충돌 map(옮긴 정점 하나, 번호 하나)을 가진 편집 소스다.
bool MapFillEditData(TerrainComponentEditData& data) noexcept {
    auto created = TerrainComponentEditData::TryCreate(MapQuads);
    auto grass = TerrainGrassMap::TryCreateEmpty(MapQuads);
    MapInput input;
    if (!created || !grass || !input.Offset(9, -300) || !input.Number(10, 1)) {
        return false;
    }

    auto collision = input.Make();
    if (!collision) {
        return false;
    }

    data = Move(created.Value());
    data.merged.heights[5] = 40000;
    data.grass.key.bytes[0] = 0x5a;
    data.grass.map = Move(grass.Value());
    data.grass.collision = Move(collision.Value());
    return true;
}

// 높이가 평평하고 칸 재질이 하나인 충돌 데이터다. 번호는 materials의 첫 번째를 쓴다.
TerrainCollisionData MapCollisionData(Span<const AssetId> materials) noexcept {
    TerrainCollisionData data(TerrainAllocator());
    data.collisionSizeQuads = MapQuads;
    data.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(MapQuads, MapQuads, 1.0));
    CHECK(data.heights.TryResize(MapVertices));
    for (uint16& height : data.heights) {
        height = HeightfieldZeroHeight;
    }

    CHECK(data.cellMaterials.TryResize(data.ComplexCellCount()));
    CHECK(data.materials.TryPushBack(BodyMaterial{}));
    CHECK(data.outputMaterials.TryAppend(materials));
    if (materials.Size() != 0) {
        CHECK(data.outputNumbers.TryResize(MapVertices));
    }

    return data;
}

} // namespace

// 차이는 int16의 끝에서 자른다.
TEST(Terrain_CollisionMapHeightOffsets) {
    const uint16 moved[] = {100, 90, 65535, 0, 32768};
    const uint16 base[] = {90, 100, 0, 65535, 0};
    const int16 expected[] = {10, -10, 32767, -32768, 32767};
    auto offsets =
        TerrainCollisionMap::HeightOffsets(Span<const uint16>(moved), Span<const uint16>(base));
    REQUIRE(offsets && offsets.Value().Size() == 5);
    for (usize index = 0; index < 5; ++index) {
        CHECK(offsets.Value()[index] == expected[index]);
    }

    CHECK(TerrainCollisionMap::HeightOffsets(Span<const uint16>(moved, 4), Span<const uint16>(base))
              .Error() == ErrorCode::InvalidArgument);
}

// 옮기지 않은 차이는 버리지만 모두 0인 번호는 남긴다: 물리 머티리얼을 정하는 머티리얼은 칠 layer의
// 것을 쓰지 않는다.
TEST(Terrain_CollisionMapKeepsWhatChangesTheCollision) {
    MapInput nothing;
    auto none = nothing.Make();
    REQUIRE(none);
    CHECK(!none.Value());

    MapInput still;
    REQUIRE(still.Offset(0, 0));
    auto dropped = still.Make();
    REQUIRE(dropped);
    CHECK(!dropped.Value());

    MapInput unnumbered;
    REQUIRE(unnumbered.Offset(0, 0) && unnumbered.Number(0, 0));
    auto numbered = unnumbered.Make();
    REQUIRE(numbered && numbered.Value());
    const TerrainCollisionMap& map = *numbered.Value();
    CHECK(map.ComponentSizeQuads() == MapQuads);
    CHECK(map.HeightOffsets().Size() == 0 && map.MaterialNumbers().Size() == MapVertices);
    REQUIRE(map.Materials().Size() == 2);
    CHECK(map.Materials()[0] == MapRock && map.Materials()[1].IsNull());

    MapInput moving;
    REQUIRE(moving.Offset(MapVertices - 1, 7));
    auto moved = moving.Make();
    REQUIRE(moved && moved.Value());
    CHECK(moved.Value()->HeightOffsets()[MapVertices - 1] == 7);
    CHECK(moved.Value()->MaterialNumbers().Size() == 0 && moved.Value()->Materials().Size() == 0);
}

TEST(Terrain_CollisionMapRefusesBadInput) {
    const auto valid = [](MapInput& input) noexcept {
        return input.Offset(1, 5) && input.Number(2, 2);
    };
    CHECK(MapErrorOf(valid) == ErrorCode::None);
    CHECK(MapErrorOf(valid, 8) == ErrorCode::InvalidArgument);
    CHECK(MapErrorOf(valid, 15) == ErrorCode::InvalidArgument);
    CHECK(MapErrorOf([&](MapInput& input) noexcept {
              return valid(input) && input.offsets.TryPopBack();
          }) == ErrorCode::InvalidArgument);
    CHECK(MapErrorOf([&](MapInput& input) noexcept {
              return valid(input) && input.numbers.TryPushBack(uint8{0});
          }) == ErrorCode::InvalidArgument);
    // 목록에 없는 번호다.
    CHECK(MapErrorOf([&](MapInput& input) noexcept {
              return valid(input) && input.Number(3, 3);
          }) == ErrorCode::InvalidArgument);
    // 번호와 목록은 함께 있다.
    CHECK(MapErrorOf([&](MapInput& input) noexcept {
              input.materials.Clear();
              return input.numbers.TryResize(MapVertices).IsOk();
          }) == ErrorCode::InvalidArgument);
    CHECK(MapErrorOf([](MapInput& input) noexcept {
              return input.materials.TryPushBack(MapRock).IsOk();
          }) == ErrorCode::InvalidArgument);

    const auto filled = [&](MapInput& input, usize count) noexcept {
        while (input.materials.Size() < count) {
            if (!input.materials.TryPushBack(MapMud)) {
                return false;
            }
        }

        return true;
    };
    CHECK(MapErrorOf([&](MapInput& input) noexcept {
              return valid(input) && filled(input, TerrainCollisionMaxOutputMaterials);
          }) == ErrorCode::None);
    CHECK(MapErrorOf([&](MapInput& input) noexcept {
              return valid(input) && filled(input, TerrainCollisionMaxOutputMaterials + 1);
          }) == ErrorCode::InvalidArgument);
}

// 해시는 모든 값을 따르고 같은 값이면 같다.
TEST(Terrain_CollisionMapHashFollowsValues) {
    const auto base = [](MapInput& input) noexcept {
        return input.Offset(1, 5) && input.Number(2, 1);
    };
    const ContentHash original = MapHashOf(base);
    CHECK(original != ContentHash{});
    CHECK(MapHashOf(base) == original);
    const ContentHash changed[] = {
        MapHashOf([](MapInput& input) noexcept { return input.Offset(1, 5); }),
        MapHashOf([](MapInput& input) noexcept { return input.Number(2, 1); }),
        MapHashOf(
            [](MapInput& input) noexcept { return input.Offset(1, -5) && input.Number(2, 1); }),
        MapHashOf(
            [](MapInput& input) noexcept { return input.Offset(2, 5) && input.Number(2, 1); }),
        MapHashOf(
            [](MapInput& input) noexcept { return input.Offset(1, 5) && input.Number(2, 2); }),
        MapHashOf(
            [](MapInput& input) noexcept { return input.Offset(1, 5) && input.Number(3, 1); }),
        MapHashOf([&](MapInput& input) noexcept {
            const bool filled = base(input);
            input.materials[0] = MapMud;
            return filled;
        }),
    };
    for (usize index = 0; index < sizeof(changed) / sizeof(changed[0]); ++index) {
        CHECK(changed[index] != ContentHash{} && changed[index] != original);
        for (usize other = 0; other < index; ++other) {
            CHECK(changed[index] != changed[other]);
        }
    }
}

// grass map과 함께 저장한다. 앞 판은 충돌 map 없음으로 읽는다.
TEST(Terrain_CollisionMapStoredWithEditData) {
    TerrainTestLogs logs;
    TerrainComponentEditData data;
    REQUIRE(MapFillEditData(data));
    CHECK(data.grass.CollisionHash() == data.grass.collision->Hash());
    CHECK(TerrainStoredGrassMap{}.CollisionHash() == ContentHash{});
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(TerrainEditDataFormat::TryWrite(data, bytes));
    auto read = TerrainEditDataFormat::TryRead(bytes.View());
    REQUIRE(read && read.Value().grass.collision);
    const TerrainCollisionMap& same = *read.Value().grass.collision;
    CHECK(same.Hash() == data.grass.collision->Hash());
    CHECK(same.HeightOffsets()[9] == -300 && same.MaterialNumbers()[10] == 1);
    CHECK(same.Materials()[0] == MapRock && same.Materials()[1].IsNull());

    // 한쪽만 있는 map도 왕복한다.
    for (const bool isMoved : {false, true}) {
        MapInput half;
        REQUIRE(isMoved ? half.Offset(3, 1) : half.Number(3, 0));
        auto made = half.Make();
        REQUIRE(made);
        data.grass.collision = Move(made.Value());
        Array<uint8> halfBytes(TerrainAllocator());
        REQUIRE(TerrainEditDataFormat::TryWrite(data, halfBytes));
        auto halfRead = TerrainEditDataFormat::TryRead(halfBytes.View());
        REQUIRE(halfRead);
        CHECK(halfRead.Value().grass.CollisionHash() == data.grass.CollisionHash());
    }

    data.grass.collision = {};
    Array<uint8> without(TerrainAllocator());
    REQUIRE(TerrainEditDataFormat::TryWrite(data, without));
    auto plain = TerrainEditDataFormat::TryRead(without.View());
    REQUIRE(plain);
    CHECK(plain.Value().grass.map && !plain.Value().grass.collision);

    // 앞 판에는 충돌 map의 byte 수와 brush 결과 수가 없다. 남는 0은 패치 수로 읽힌다.
    Array<uint8> older(TerrainAllocator());
    REQUIRE(MakeOlderTerrainEditData(
        Span<const uint8>(without.Data(), without.Size() - MapSizeBytes - MapStageCountBytes),
        MapEditVersionBefore, older));
    auto olderRead = TerrainEditDataFormat::TryRead(older.View());
    REQUIRE(olderRead);
    CHECK(olderRead.Value().grass.map && !olderRead.Value().grass.collision);
    CHECK(olderRead.Value().grass.key == data.grass.key);
    CHECK(logs.Warnings() == 0);
}

// 충돌 map이 어긋나면 저장한 그림을 통째로 버리고 높이는 읽는다: 다시 만들 수 있는 값이다.
TEST(Terrain_CollisionMapDamageKeepsTheHeights) {
    TerrainTestLogs logs;
    TerrainComponentEditData data;
    REQUIRE(MapFillEditData(data));
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(TerrainEditDataFormat::TryWrite(data, bytes));
    data.grass.collision = {};
    Array<uint8> without(TerrainAllocator());
    REQUIRE(TerrainEditDataFormat::TryWrite(data, without));
    // 마커 1, 차이 64 × 2, 수 4, 목록 2 × 16, 번호 64다.
    constexpr usize CollisionBytes = 1 + MapVertices * 2 + 4 + 2 * 16 + MapVertices;
    REQUIRE(bytes.Size() == without.Size() + CollisionBytes);
    const usize start = without.Size() - MapTailBytes;
    const usize count = start + 1 + MapVertices * 2;
    const usize numbers = start + CollisionBytes - MapVertices;
    uint32 warnings = 0;
    const auto dropsTheMap = [&](usize offset, uint8 value) noexcept {
        const uint8 before = bytes[offset];
        bytes[offset] = value;
        auto damaged = TerrainEditDataFormat::TryRead(bytes.View());
        bytes[offset] = before;
        ++warnings;
        return damaged && !damaged.Value().grass.map && !damaged.Value().grass.collision &&
               damaged.Value().grass.key == ContentHash{} &&
               damaged.Value().merged.heights[5] == 40000 && logs.Warnings() == warnings;
    };
    CHECK(dropsTheMap(start, 0));
    CHECK(dropsTheMap(start, 0x83));
    CHECK(dropsTheMap(start, 1));
    CHECK(dropsTheMap(count, 0));
    CHECK(dropsTheMap(count, static_cast<uint8>(TerrainCollisionMaxOutputMaterials + 1)));
    CHECK(dropsTheMap(numbers, 3));

    // 바깥의 길이가 어긋난 것은 손상이다.
    bytes[start - MapSizeBytes + 3] = 0xff;
    auto broken = TerrainEditDataFormat::TryRead(bytes.View());
    CHECK(!broken && broken.Error() == ErrorCode::CorruptData);
    CHECK(logs.Warnings() == warnings);
}

// component는 grass map 없는 충돌 map과 다른 크기의 것을 받지 않는다. 거부하면 앞의 것이 남는다.
TEST(Terrain_CollisionMapNeedsItsGrassMap) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    auto added = world.AddComponent<TerrainComponent>(terrain.Value());
    REQUIRE(added);
    TerrainComponentEditData data;
    REQUIRE(MapFillEditData(data));
    const ContentHash original = data.grass.CollisionHash();
    TerrainStoredGrassMap unpaired;
    unpaired.collision = data.grass.collision;
    TerrainStoredGrassMap resized;
    auto grass = TerrainGrassMap::TryCreateEmpty(MapQuads);
    REQUIRE(grass);
    resized.map = Move(grass.Value());
    Array<int16> offsets(TerrainAllocator());
    REQUIRE(offsets.TryResize(16 * 16));
    offsets[0] = 1;
    auto other = TerrainCollisionMap::TryCreate(15, Move(offsets), Array<uint8>(TerrainAllocator()),
                                                Array<AssetId>(TerrainAllocator()));
    REQUIRE(other);
    resized.collision = Move(other.Value());
    REQUIRE(world.With<TerrainComponent>(added.Value(), [&](TerrainComponent& value) noexcept {
        value.componentSizeQuads = MapQuads;
        value.subsectionSizeQuads = MapQuads;
        value.numSubsections = 1;
        REQUIRE(value.SetEditData(Move(data)));
        for (TerrainStoredGrassMap* bad : {&unpaired, &resized}) {
            CHECK(value.StoreGrassMap(Move(*bad), Array<TerrainNamedGrassType>(TerrainAllocator()))
                      .Error() == ErrorCode::InvalidArgument);
            CHECK(value.EditData()->grass.CollisionHash() == original);
        }
    }));
    REQUIRE(world.Shutdown());
}

// 물리 머티리얼의 참조는 충돌 데이터와 함께 바뀐다: 머티리얼 그래프의 참조는 게임에 없다.
TEST(Terrain_CollisionKeepsItsOutputMaterials) {
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    REQUIRE(terrain);
    auto added = world.AddComponent<TerrainCollisionComponent>(terrain.Value());
    REQUIRE(added);
    const AssetId materials[] = {MapRock, AssetId{}, MapMud};
    REQUIRE(world.With<TerrainCollisionComponent>(
        added.Value(), [&](TerrainCollisionComponent& value) noexcept {
            CHECK(value.outputPhysicalMaterials.IsEmpty());
            CHECK(value.SetCollisionData(MapCollisionData(Span<const AssetId>(materials))));
            REQUIRE(value.outputPhysicalMaterials.Size() == 3);
            for (usize index = 0; index < 3; ++index) {
                CHECK(value.outputPhysicalMaterials[index].asset == materials[index]);
            }

            // 어긋난 데이터를 거부하면 참조도 그대로다.
            TerrainCollisionData broken = MapCollisionData(Span<const AssetId>(materials, 1));
            broken.outputNumbers[0] = 2;
            CHECK(value.SetCollisionData(Move(broken)).Error() == ErrorCode::InvalidArgument);
            CHECK(value.outputPhysicalMaterials.Size() == 3);

            CHECK(value.SetCollisionData(MapCollisionData(Span<const AssetId>())));
            CHECK(value.outputPhysicalMaterials.IsEmpty());
            CHECK(value.SetCollisionData(MapCollisionData(Span<const AssetId>(materials, 1))));
            CHECK(value.outputPhysicalMaterials.Size() == 1);
            value.ResetCollisionData();
            CHECK(value.outputPhysicalMaterials.IsEmpty());
        }));
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_collision_map_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
