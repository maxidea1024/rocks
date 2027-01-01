#include "../Private/LevelContentHash.h"
#include "LevelCellCookTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellRecord.generated.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 게임 서버와 클라이언트가 같은 레벨을 쿠킹했는지 가리는 해시의 시험이다
// (Docs/Design/GameNetworking 6.69·6.70절). 놓치면 접속한 뒤에 값이 조용히 어긋나므로 해시가 보는
// 칸마다 바꿔 본다.
namespace rocks::level_content_hash_tests_file {

using namespace level_cell_cook_test;
using level_detail::HashLevelContent;
using level_detail::LevelRecodePart;
using world_fixture::EditorMarkerActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

constexpr Guid RowType{0x7c01, 1};
constexpr Guid RowOwner{0x7c01, 2};
constexpr Guid RowSubobject{0x7c01, 3};
constexpr Guid RowEntity{0x7c01, 4};
constexpr uint64 RowLevel = 5301;

WorldBodyType TypeRow() noexcept {
    WorldBodyType row;
    row.type = RowType;
    row.schemaVersion = 3;
    row.classDefaults.bytes[0] = 7;
    return row;
}

WorldBodySubobject SubobjectRow() noexcept {
    WorldBodySubobject row;
    row.owner = RowOwner;
    row.subobject = RowSubobject;
    row.defaults.bytes[0] = 9;
    return row;
}

// 해시의 입력을 손으로 만든 것이다.
struct HandMade {
    explicit HandMade(Allocator& allocator) noexcept
        : main(allocator), entities(allocator), layerTypes(allocator), cells(allocator),
          parts(allocator) {
        const uint8 body[] = {1, 2, 3};
        const uint8 cellBody[] = {4, 5};
        REQUIRE(main.bytes.TryAppend(Span<const uint8>(body)));
        REQUIRE(main.description.types.TryPushBack(TypeRow()));
        REQUIRE(main.description.subobjects.TryPushBack(SubobjectRow()));
        LevelEntityLevel row(allocator);
        row.entity = RowEntity;
        REQUIRE(row.level.TryAssign(asset_test::FixedId(RowLevel), ""));
        REQUIRE(entities.TryPushBack(Move(row)));
        REQUIRE(layerTypes.TryPushBack(WorldLayerType::Runtime));
        StreamingCellRecord cell(allocator);
        cell.x = 1;
        cell.y = 2;
        cell.z = 3;
        REQUIRE(cell.layers.TryPushBack(static_cast<uint16>(0)));
        REQUIRE(cell.bodyTypes.TryPushBack(TypeRow()));
        REQUIRE(cell.bodySubobjects.TryPushBack(SubobjectRow()));
        REQUIRE(cells.TryPushBack(Move(cell)));
        LevelRecodePart part(allocator);
        REQUIRE(part.body.bytes.TryAppend(Span<const uint8>(cellBody)));
        REQUIRE(parts.TryPushBack(Move(part)));
    }

    Result<ContentHash> Hash() const noexcept {
        return HashLevelContent(
            {main, entities.View(), layerTypes.View(), cells.View(), parts.View()});
    }

    LevelBodyEncodeResult main;
    Array<LevelEntityLevel> entities;
    Array<WorldLayerType> layerTypes;
    Array<StreamingCellRecord> cells;
    Array<LevelRecodePart> parts;
};

// 한 칸을 바꾼 해시가 바꾸지 않은 것과 다른지다.
template <class Edit>
bool Matters(Edit&& edit) noexcept {
    SystemAllocator allocator;
    HandMade base(allocator);
    HandMade changed(allocator);
    edit(changed);
    auto before = base.Hash();
    auto after = changed.Hash();
    CHECK((before && after));
    return before && after && before.Value() != after.Value();
}

// 셀 밖(주 레벨)과 셀 안에 SaveActor가 하나씩 있는 레벨이다.
struct ContentScene {
    explicit ContentScene(const char* name) noexcept : scene(name) {
        REQUIRE(scene.ready);
        REQUIRE(EnableStreaming(scene));
        always = scene.Spawn<SaveActor>();
        placed = PointActor<SaveActor>(scene, Vec3d(100.0, 100.0, 0.0));
        REQUIRE((!always.IsNull() && !placed.IsNull()));
    }

    // 저장하고 쿠킹한 해시다. 실패하면 0이다.
    ContentHash Cook(const CellCookOptions& options = {}) noexcept {
        auto saved = scene.Save();
        CHECK(saved);
        CellCook cooked(scene.env.allocator);
        auto result = CookMain(scene, cooked, options);
        CHECK((result && !(cooked.contentHash == ContentHash{})));
        return saved && result ? cooked.contentHash : ContentHash{};
    }

    bool SetScore(ObjectHandle actor, int32 score) noexcept {
        return scene.world
            ->With<SaveActor>(actor, [&](SaveActor& value) noexcept { value.score = score; })
            .IsOk();
    }

    DescriptorScene scene;
    ObjectHandle always;
    ObjectHandle placed;
};

} // namespace

TEST(LevelContentHash_CoversEveryPartOfTheBodies) {
    CHECK(Matters([](HandMade& value) noexcept { value.main.bytes[2] = 0; }));
    CHECK(Matters([](HandMade& value) noexcept { value.main.bytes.Clear(); }));
    CHECK(Matters([](HandMade& value) noexcept { value.parts[0].body.bytes[1] = 0; }));
    // 저장한 byte에 없는 기본값이다. 코드만 다른 두 쪽을 가린다.
    CHECK(Matters([](HandMade& value) noexcept {
        value.main.description.types[0].classDefaults.bytes[31] = 1;
    }));
    CHECK(Matters([](HandMade& value) noexcept {
        value.main.description.subobjects[0].defaults.bytes[31] = 1;
    }));
    CHECK(Matters(
        [](HandMade& value) noexcept { value.main.description.types[0].schemaVersion = 4; }));
    CHECK(Matters([](HandMade& value) noexcept { value.main.description.types[0].type = {}; }));
    CHECK(Matters([](HandMade& value) noexcept { value.main.description.subobjects.Clear(); }));
    CHECK(
        Matters([](HandMade& value) noexcept { value.cells[0].bodyTypes[0].classDefaults = {}; }));
    CHECK(
        Matters([](HandMade& value) noexcept { value.cells[0].bodySubobjects[0].defaults = {}; }));
}

TEST(LevelContentHash_CoversWhatDecidesWhenACellIsOn) {
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].grid = 1; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].spatial = false; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].hierarchyLevel = 1; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].x = 2; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].y = -2; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].z = 0; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].clientOnlyVisible = true; }));
    CHECK(Matters([](HandMade& value) noexcept { value.cells[0].layers.Clear(); }));
    CHECK(Matters([](HandMade& value) noexcept { value.layerTypes[0] = WorldLayerType::Editor; }));
    CHECK(Matters([](HandMade& value) noexcept { value.entities[0].entity = {}; }));
    CHECK(Matters([](HandMade& value) noexcept { value.entities.Clear(); }));
    CHECK(Matters([](HandMade& value) noexcept {
        REQUIRE(value.entities[0].level.TryAssign(asset_test::FixedId(RowLevel + 1), ""));
    }));
    CHECK(Matters([](HandMade& value) noexcept {
        value.cells.Clear();
        value.parts.Clear();
    }));
}

// 읽는 순서와 판정 거리는 서버와 클라이언트가 달라도 된다. 이름과 경로는 표시용이다.
TEST(LevelContentHash_LeavesOutWhatOnlyOneSideUses) {
    CHECK(!Matters([](HandMade& value) noexcept {
        StreamingCellRecord& cell = value.cells[0];
        REQUIRE(cell.name.TryAssign("Renamed"));
        cell.priority = 5;
        cell.contentMax = Vec3d(1.0, 1.0, 1.0);
        cell.baseNavigation = false;
        cell.bodyCodec = WorldBodyCodec::Zstd;
        cell.bodyRawBytes = 2;
    }));
    CHECK(!Matters([](HandMade& value) noexcept {
        REQUIRE(value.entities[0].level.TryAssign(asset_test::FixedId(RowLevel), "/Game/Moved"));
    }));
}

// 서버는 HLOD 셀을 쿠킹하지 않는다. 있든 없든, 내용이 다르든 같은 해시여야
// 접속된다(Docs/Design/Hlod 5.6절).
TEST(LevelContentHash_LeavesOutHlodCells) {
    const auto addHlod = [](HandMade& value, uint8 body) noexcept {
        StreamingCellRecord cell(value.cells.GetAllocator());
        cell.hlod = true;
        cell.grid = 1;
        cell.clientOnlyVisible = true;
        REQUIRE(cell.bodyTypes.TryPushBack(TypeRow()));
        REQUIRE(value.cells.TryPushBack(Move(cell)));
        LevelRecodePart part(value.parts.GetAllocator());
        REQUIRE(part.body.bytes.TryPushBack(body));
        REQUIRE(value.parts.TryPushBack(Move(part)));
    };
    CHECK(!Matters([&](HandMade& value) noexcept { addHlod(value, 6); }));
    CHECK(!Matters([&](HandMade& value) noexcept {
        addHlod(value, 7);
        addHlod(value, 8);
    }));
    // 차례에 기대지 않는다: 보통 셀의 앞에 있어도 같다.
    CHECK(!Matters([&](HandMade& value) noexcept {
        addHlod(value, 6);
        StreamingCellRecord cell = Move(value.cells[1]);
        value.cells[1] = Move(value.cells[0]);
        value.cells[0] = Move(cell);
        LevelRecodePart part = Move(value.parts[1]);
        value.parts[1] = Move(value.parts[0]);
        value.parts[0] = Move(part);
    }));
    // 보통 셀은 HLOD 셀이 있어도 그대로 본다.
    CHECK(Matters([&](HandMade& value) noexcept {
        addHlod(value, 6);
        value.parts[0].body.bytes[1] = 0;
    }));
}

TEST(LevelContentHash_NeedsABodyForEveryCell) {
    SystemAllocator allocator;
    HandMade value(allocator);
    value.parts.Clear();
    CHECK(value.Hash().Error() == ErrorCode::InvalidArgument);
}

// 저장한 레벨에서 쿠킹까지 간다. 값 하나, 자리 하나를 고치면 다르고 되돌리면 같다.
TEST(LevelContentHash_FollowsSavedValues) {
    ContentScene level("level-content-values");
    DescriptorScene& scene = level.scene;
    const ContentHash base = level.Cook();
    CHECK(level.Cook() == base);

    REQUIRE(level.SetScore(level.always, 5));
    const ContentHash scored = level.Cook();
    CHECK(scored != base);
    REQUIRE(level.SetScore(level.always, 0));
    CHECK(level.Cook() == base);

    // 셀 안의 Actor다.
    REQUIRE(level.SetScore(level.placed, 5));
    const ContentHash cell = level.Cook();
    CHECK((cell != base && cell != scored));
    REQUIRE(level.SetScore(level.placed, 0));

    // 같은 셀 안에서 조금 옮긴 것과 component만의 값이다.
    ObjectHandle root;
    REQUIRE(scene.world->With<Actor>(level.placed,
                                     [&](Actor& actor) noexcept { root = actor.RootComponent(); }));
    const auto move = [&](double x) noexcept {
        return Done(scene.world->With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(x, 100.0, 0.0)).IsOk();
        }));
    };
    REQUIRE(move(101.0));
    CHECK(level.Cook() != base);
    REQUIRE(move(100.0));
    CHECK(level.Cook() == base);
    REQUIRE(Done(scene.world->With<SaveComponent>(
        root, [](SaveComponent& value) noexcept { return value.values.TryPushBack(1).IsOk(); })));
    CHECK(level.Cook() != base);
}

// 서버와 클라이언트는 다른 대상으로 쿠킹한다. 압축과 배치가 달라도 같아야 하고, 편집기만 쓰는 것과
// 화면용 데이터는 넣지 않는다.
TEST(LevelContentHash_IsTheSameForEveryTarget) {
    ContentScene level("level-content-targets");
    const ContentHash base = level.Cook();
    CellCookOptions server;
    server.sidecar = false;
    CHECK(level.Cook(server) == base);
    CellCookOptions packed;
    packed.codec = CookBulkCodec::Zstd;
    CHECK(level.Cook(packed) == base);
    packed.highQualityLightmaps = false;
    CHECK(level.Cook(packed) == base);

    REQUIRE(!PointActor<EditorMarkerActor>(level.scene, Vec3d(100.0, 0.0, 0.0)).IsNull());
    CHECK(level.Cook() == base);
}

} // namespace rocks::level_content_hash_tests_file
