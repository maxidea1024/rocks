#include "NetInterestTestSupport.h"
#include "NetWorldLevelTestSupport.h"

#include <NetReplication/NetServerLevels.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Streaming/IStreamingCellLocator.h>

// 발밑의 셀을 올린 연결에만 보내는 Actor의 시험이다(Docs/Design/GameNetworking 7.29절). 셀을
// 기다리는 규칙은 NetReplication의 NetServerCellTests가, 자리에서 셀을 고르는 규칙은
// WorldStreaming의 StreamingCellIndexTests가 본다.
namespace rocks::net::test::net_world_cell_tests_file {

namespace {

constexpr double FloorEnd = 500.0;

// x가 0에서 FloorEnd까지인 자리의 셀 하나다.
struct OneFloor final : IStreamingCellLocator {
    explicit OneFloor(World& where) noexcept : world(where) {
        CHECK(world.SetStreamingCellLocator(this));
    }

    ~OneFloor() {
        CHECK(world.SetStreamingCellLocator(nullptr));
    }

    Result<void> AppendCellLevelsAt(const Vec3d& place,
                                    Array<ObjectHandle>& out) const noexcept override {
        ++calls;
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        const bool isInside = !level.IsNull() && 0.0 <= place.x && place.x <= FloorEnd;
        return isInside ? out.TryPushBack(level) : Result<void>::Success();
    }

    World& world;
    ObjectHandle level;
    ErrorCode error = ErrorCode::None;
    mutable uint32 calls = 0;
};

// 클라이언트의 시점은 원점이고, 새로 올린 셀을 기다려 주지 않는다.
struct CellLink {
    CellLink() noexcept : floor(link.Server()) {
        const Vec3d views[] = {{0.0, 0.0, 0.0}};
        Interest().SetViews(link.connection, views);
        Interest().SetSettings({.cellWaitMs = 0});
    }

    NetInterest& Interest() noexcept {
        return link.server.Server().Interest();
    }

    void OpenServer() noexcept {
        floor.level = link.OpenServer({.cell = 0});
        REQUIRE(!floor.level.IsNull());
    }

    void OpenClient() noexcept {
        REQUIRE(!link.OpenClient({.cell = 0}).IsNull());
    }

    void SetNeedsCell(ObjectHandle actor, bool needsCell) noexcept {
        World& world = link.Server();
        auto type = world.Objects().AcquireType(world.Access(), actor);
        PropertyPathBuffer path;
        CHECK((type &&
               ParsePropertyPath(type.Value(), StringView("replication.requireLoadedCell"), path)));
        FieldValue value(NetAllocator());
        value.kind = ValueKind::Bool;
        value.boolean = needsCell;
        CHECK(PathWrite(world.Objects(), world.Access(), actor, path.View(), value));
    }

    ObjectHandle Spawn(double x, bool needsCell) noexcept {
        const ObjectHandle actor = link.server.Spawn(PlacedType(), false);
        MoveActor(link.Server(), actor, Vec3d(x, 0.0, 0.0));
        SetNeedsCell(actor, needsCell);
        WriteCullDistance(link.Server(), actor, 10'000.0f);
        CHECK(link.server.SetFilter(actor, NetFilterKind::Spatial));
        CHECK(link.server.SetReplicated(actor, true));
        return actor;
    }

    bool Has(ObjectHandle actor) noexcept {
        return !link.Remote(actor).IsNull();
    }

    void Step(uint32 count = 1) noexcept {
        for (; count != 0; --count) {
            CHECK(link.Step());
        }
    }

    LevelLink link;
    OneFloor floor;
};

} // namespace

TEST(NetWorldCell_ActorsWaitForTheirFloor) {
    CellLink cells;
    GameLogCounter logs(cells.link.server.allocator);
    cells.OpenServer();
    const ObjectHandle walker = cells.Spawn(100.0, true);
    const ObjectHandle crate = cells.Spawn(100.0, false);
    const ObjectHandle outside = cells.Spawn(600.0, true);
    cells.Step(3);
    CHECK((!cells.Has(walker) && cells.Has(crate) && cells.Has(outside)));
    cells.OpenClient();
    cells.Step(2);
    CHECK((cells.Has(walker) && cells.Has(crate) && cells.Has(outside)));

    REQUIRE(cells.link.Client().DestroyLevel(cells.link.clientLevel));
    cells.Step(2);
    CHECK((!cells.Has(walker) && cells.Has(crate) && cells.Has(outside)));
    // 셀이 없는 곳으로 나오면 보이고, 들어가면 사라진다.
    MoveActor(cells.link.Server(), walker, Vec3d(700.0, 0.0, 0.0));
    MoveActor(cells.link.Server(), outside, Vec3d(200.0, 0.0, 0.0));
    cells.Step(2);
    CHECK((cells.Has(walker) && cells.Has(crate) && !cells.Has(outside)));
    CHECK(IsQuiet(logs));
}

// 서버가 셀을 내리면 세지 않는다. 가만히 있던 것도 다시 찾는다.
TEST(NetWorldCell_FloorsMayGoAway) {
    CellLink cells;
    cells.OpenServer();
    const ObjectHandle walker = cells.Spawn(100.0, true);
    cells.Step(2);
    REQUIRE(!cells.Has(walker));
    const uint32 calls = cells.floor.calls;
    cells.Step(5);
    CHECK(cells.floor.calls == calls); // 바뀐 것이 없으면 찾지 않는다
    REQUIRE(cells.link.Server().DestroyLevel(cells.floor.level));
    cells.floor.level = {};
    cells.Step(2);
    CHECK(cells.Has(walker));
    cells.OpenServer();
    cells.Step(2);
    CHECK(!cells.Has(walker));
}

// 붙은 것은 맨 위의 것의 설정과 자리를 쓴다. 떼면 자기 것을 쓴다.
TEST(NetWorldCell_PassengersFollowTheCar) {
    CellLink cells;
    World& world = cells.link.Server();
    cells.OpenServer();
    const ObjectHandle car = cells.Spawn(100.0, true);
    const ObjectHandle rider = cells.Spawn(100.0, false);
    AttachActor(world, rider, RootOf(world, car));
    cells.Step(3);
    CHECK((!cells.Has(car) && !cells.Has(rider)));
    MoveActor(world, car, Vec3d(700.0, 0.0, 0.0));
    cells.Step(2);
    CHECK((cells.Has(car) && cells.Has(rider)));
    MoveActor(world, car, Vec3d(100.0, 0.0, 0.0));
    cells.Step(2);
    CHECK((!cells.Has(car) && !cells.Has(rider)));
    DetachActor(world, rider);
    cells.Step(2);
    CHECK((!cells.Has(car) && cells.Has(rider)));
}

TEST(NetWorldCell_TheRuleMayChange) {
    CellLink cells;
    cells.OpenServer();
    const ObjectHandle walker = cells.Spawn(100.0, false);
    cells.Step(2);
    REQUIRE(cells.Has(walker));
    cells.SetNeedsCell(walker, true);
    cells.Step(2);
    CHECK(!cells.Has(walker));
    cells.SetNeedsCell(walker, false);
    cells.Step(2);
    CHECK(cells.Has(walker));
    // 복제를 껐다 켜도 셀을 다시 찾는다.
    cells.SetNeedsCell(walker, true);
    REQUIRE(cells.link.server.SetReplicated(walker, false));
    cells.Step(3);
    REQUIRE(cells.link.server.SetReplicated(walker, true));
    cells.Step(2);
    CHECK(!cells.Has(walker));
    cells.OpenClient();
    cells.Step(2);
    CHECK(cells.Has(walker));
}

// 두 쪽이 알아볼 key가 없는 레벨은 아무도 보고할 수 없으므로 세지 않는다.
TEST(NetWorldCell_LevelsWithoutAKeyDoNotCount) {
    CellLink cells;
    auto level = cells.link.Server().CreateLevel("Nameless");
    REQUIRE(level);
    cells.floor.level = level.Value();
    const ObjectHandle walker = cells.Spawn(100.0, true);
    cells.Step(2);
    CHECK((cells.Has(walker) && cells.floor.calls != 0));
}

// 셀을 찾지 못한 동안에는 새로 보내지 않고, 다음 패스에 다시 찾는다.
TEST(NetWorldCell_FailedSearchesAreRetried) {
    CellLink cells;
    cells.OpenServer();
    cells.OpenClient();
    cells.Step(2);
    cells.floor.error = ErrorCode::OutOfMemory;
    const ObjectHandle walker = cells.Spawn(100.0, true);
    cells.Step(3);
    const NetObjectId id = cells.link.server.Find(walker);
    REQUIRE(!id.IsNull());
    CHECK((!cells.Has(walker) && !cells.Interest().IsSettled(id.Index())));
    CHECK(cells.floor.calls >= 3);
    cells.floor.error = ErrorCode::None;
    cells.Step(2);
    CHECK((cells.Has(walker) && cells.Interest().IsSettled(id.Index())));

    // 어느 할당이 실패해도 다음 패스에는 맞다. 클라이언트에 없는 셀이다.
    REQUIRE(cells.link.Client().DestroyLevel(cells.link.clientLevel));
    cells.Step(3);
    REQUIRE(!cells.Has(walker));
    uint64 attempt = 0;
    bool failed = true;
    while (failed && ++attempt < 200) {
        const ObjectHandle fresh = cells.Spawn(100.0, true);
        cells.link.server.failing.FailOnAttempt(attempt);
        cells.link.server.Frame(); // 시작하며 등록한다
        cells.link.server.Send();
        failed = cells.link.server.failing.Attempts() >= attempt;
        cells.link.server.failing.DisableFailure();
        CHECK(!cells.link.server.Reaches(cells.link.connection, fresh));
        cells.Step(2);
        CHECK(!cells.Has(fresh));
        CHECK(cells.Interest().IsSettled(cells.link.server.Find(fresh).Index()));
        REQUIRE(cells.link.Server().DestroyActor(fresh));
        cells.Step(2);
    }

    CHECK((attempt > 1 && attempt < 200));
}

} // namespace rocks::net::test::net_world_cell_tests_file
