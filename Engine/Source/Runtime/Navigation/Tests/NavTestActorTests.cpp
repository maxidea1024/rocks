// navigation 시험용 Actor의 시험이다(Docs/Design/Navigation 10.4·10.7절 NV10b): 짝, 다시 찾는 때,
// 필드, 게임 World, 숨김, invoker, 그림과 글자. 모두 화면에 나온 것으로 본다.
#include "NavLevelAttachFixture.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Navigation/Testing/NavTestActor.generated.h>
#include <Navigation/Testing/NavTestActor.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>

namespace rocks::test::nav_test_actor_tests_file {

using namespace nav_level_attach_fixture;

namespace {

constexpr float PathThickness = 2.0f;
constexpr float QueryThickness = 2.5f;
constexpr double PointTolerance = 5.0; // cm
constexpr double FrameSeconds = 1.0 / 60.0;
constexpr Color Orange(255, 128, 0);
constexpr Color OpenColor(255, 128, 0);
constexpr Color ClosedColor(255, 196, 0);
// 곧은 길을 막는 구멍이다(기본 반 크기 100의 배율).
const Vec3d WallHole(1.0, 8.0, 3.0);
// tile의 경계(x·y = 0)를 피한 자리다(cm).
const Vec3d West(-1500.0, 300.0, 0.0);
const Vec3d East(1500.0, 300.0, 0.0);
const Vec3d North(300.0, 1500.0, 0.0);
const Vec3d Outside(6000.0, 300.0, 0.0);

bool NearFlat(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) < PointTolerance && math::Abs(a.y - b.y) < PointTolerance;
}

struct TestScene : AttachFixture {
    explicit TestScene(WorldKind worldKind = WorldKind::Editor, StringView layer = {}) noexcept
        : AttachFixture(DebugDrawWorld{.kind = worldKind, .layer = layer, .navTests = true}),
          kind(worldKind) {
    }

    // 넓은 바닥을 짓는다.
    bool Open() noexcept {
        if (!ready || !AddWideFloor()) {
            return false;
        }

        return kind == WorldKind::Editor ? Navigation().Rebuild().IsOk()
                                         : world->BeginPlay().IsOk();
    }

    // 한 프레임을 돌리고 그린다.
    bool Frame() noexcept {
        const bool ran =
            kind == WorldKind::Editor ? world->UpdateEditorFrame(FrameSeconds).IsOk() : Tick();
        const DebugDrawView view{};
        world->GetSubsystem<LineBatchSubsystem>()->DrawSources(&view);
        world->GetSubsystem<DebugTextSubsystem>()->DrawSources(&view);
        return ran;
    }

    ObjectHandle Place(const Vec3d& at, bool searchStart = false) noexcept {
        auto actor = world->SpawnActor<NavTestActor>(
            SpawnParams::At(Transform(Quatd::Identity(), at, Vec3d(1.0, 1.0, 1.0))));
        if (!actor) {
            return {};
        }

        Edit(actor.Value(), [&](NavTestActor& value) noexcept { value.searchStart = searchStart; });
        return actor.Value();
    }

    template <class Change>
    void Edit(ObjectHandle actor, Change&& change) noexcept {
        CHECK(world->With<NavTestActor>(actor, change).IsOk());
    }

    void Pair(ObjectHandle from, ObjectHandle to) noexcept {
        Edit(from,
             [&](NavTestActor& value) noexcept { value.otherActor = WeakObjectRef<Actor>(to); });
    }

    bool Move(ObjectHandle actor, const Vec3d& to) noexcept {
        auto root = world->With<Actor>(
            actor, [](const Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return false;
        }

        auto moved = world->With<SceneComponent>(root.Value(), [&](SceneComponent& base) noexcept {
            return base.SetRelativeLocation(to).IsOk();
        });
        return moved && moved.Value();
    }

    bool Destroy(ObjectHandle actor) noexcept {
        return world->DestroyActor(actor).IsOk() && world->Settle().IsOk();
    }

    const LineBatcher& Lines() noexcept {
        return world->GetSubsystem<LineBatchSubsystem>()->SourceBatcher();
    }

    const DebugTextBatch& Texts() noexcept {
        return world->GetSubsystem<DebugTextSubsystem>()->SourceBatch();
    }

    bool DrawsNothing() noexcept {
        return Lines().IsEmpty() && Texts().IsEmpty();
    }

    usize CountLines(Color color, float thickness) noexcept {
        usize count = 0;
        for (const BatchedLine& line : Lines().Lines()) {
            count += line.color == color && line.thickness == thickness ? 1u : 0u;
        }

        return count;
    }

    usize CountTriangles(Color color) noexcept {
        usize count = 0;
        for (const BatchedTriangle& triangle : Lines().Triangles()) {
            count += triangle.color == color ? 1u : 0u;
        }

        return count;
    }

    // from에서 to로 바로 가는 선이 있는지다.
    bool HasLine(const Vec3d& from, const Vec3d& to, Color color, float thickness) noexcept {
        for (const BatchedLine& line : Lines().Lines()) {
            if (line.color == color && line.thickness == thickness && NearFlat(line.start, from) &&
                NearFlat(line.end, to)) {
                return true;
            }
        }

        return false;
    }

    // West에서 시작한 경로의 다음 점이다. 경로가 없으면 West다.
    Vec3d FirstPathPoint() noexcept {
        for (const BatchedLine& line : Lines().Lines()) {
            if (line.color == Color::Red() && line.thickness == PathThickness &&
                NearFlat(line.start, West)) {
                return line.end;
            }
        }

        return West;
    }

    bool HasStraightPath(const Vec3d& from, const Vec3d& to) noexcept {
        return HasLine(from, to, Color::Red(), PathThickness);
    }

    // at에 놓은 Actor 위의 결과 글자다. 없으면 비어 있다.
    StringView StatusAt(const Vec3d& at) noexcept {
        for (const DebugTextLabel& label : Texts().Labels()) {
            if (label.anchor == DebugTextAnchor::BottomCenter && NearFlat(label.location, at)) {
                return Texts().TextOf(label);
            }
        }

        return {};
    }

    // node나 경로의 점에 붙은 글자의 수다.
    usize PointLabelCount() noexcept {
        usize count = 0;
        for (const DebugTextLabel& label : Texts().Labels()) {
            count += label.anchor == DebugTextAnchor::TopLeft ? 1u : 0u;
        }

        return count;
    }

    WorldKind kind;
};

} // namespace

// 짝은 가리키는 것, 가리켜 주는 것, 아무도 고르지 않은 것의 차례다.
TEST(NavTestActor_PartnerRules) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    const ObjectHandle free = scene.Place(North);
    const ObjectHandle other = scene.Place(East);
    REQUIRE(!start.IsNull() && !free.IsNull() && !other.IsNull());
    scene.Pair(start, other);
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East) && !scene.HasStraightPath(West, North));

    scene.Pair(start, {});
    scene.Pair(other, start);
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East) && !scene.HasStraightPath(West, North));

    scene.Pair(other, {});
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, North) && !scene.HasStraightPath(West, East));

    // 자기를 가리키면 가리키지 않은 것과 같다.
    scene.Pair(start, start);
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, North));
}

// 서로를 가리키는 시작 둘은 두 방향을 모두 그린다. 짝이 될 것이 없으면 그렇다고 적는다.
TEST(NavTestActor_BothWaysAndNoPartner) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle west = scene.Place(West, true);
    const ObjectHandle east = scene.Place(East, true);
    REQUIRE(!west.IsNull() && !east.IsNull());
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West) == "No partner" && scene.StatusAt(East) == "No partner");
    CHECK(scene.CountLines(Color::Red(), PathThickness) == 0);

    scene.Pair(west, east);
    scene.Pair(east, west);
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East) && scene.HasStraightPath(East, West));
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));
    CHECK(scene.StatusAt(East).StartsWith("Path: cost "));
}

// 짝이 없어지면 다른 짝을 찾고, 시작이 없어지면 아무것도 남지 않는다.
TEST(NavTestActor_DestroyedActorsAreDropped) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    const ObjectHandle first = scene.Place(East);
    const ObjectHandle second = scene.Place(North);
    REQUIRE(!start.IsNull() && !first.IsNull() && !second.IsNull());
    scene.Pair(start, first);
    REQUIRE(scene.Frame());
    REQUIRE(scene.HasStraightPath(West, East));
    REQUIRE(scene.Destroy(first));
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, North) && !scene.HasStraightPath(West, East));
    // 가리키던 Actor가 없어진 Actor도 아무도 고르지 않은 것이다.
    const ObjectHandle third = scene.Place(East);
    REQUIRE(!third.IsNull());
    scene.Pair(start, {});
    scene.Pair(second, third);
    REQUIRE(scene.Destroy(third));
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, North));
    REQUIRE(scene.Destroy(second));
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West) == "No partner");
    REQUIRE(scene.Destroy(start));
    REQUIRE(scene.Frame());
    CHECK(scene.DrawsNothing());
}

// 바뀐 것이 없으면 다시 찾지 않는다. 옮기거나 navmesh가 바뀌면 다시 찾는다.
TEST(NavTestActor_SearchesAgainOnChange) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    const ObjectHandle end = scene.Place(East);
    REQUIRE(!start.IsNull() && !end.IsNull());
    REQUIRE(scene.Frame());
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(text.TryAppend(scene.StatusAt(West)));
    REQUIRE(text.View().StartsWith("Path: cost "));
    for (int frame = 0; frame < 5; ++frame) {
        REQUIRE(scene.Frame());
        // 걸린 시간까지 같으면 다시 찾지 않은 것이다.
        CHECK(scene.StatusAt(West) == text.View());
    }

    REQUIRE(scene.Move(end, North));
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, North));
    REQUIRE(scene.Move(end, East));
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East));

    // 길을 막았다가 치운다.
    const ObjectHandle hole = scene.AddHole(Vec3d::Zero(), {}, WallHole);
    REQUIRE(!hole.IsNull());
    REQUIRE(scene.Navigation().Rebuild());
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));
    CHECK(!scene.HasStraightPath(West, East));
    REQUIRE(scene.Destroy(hole));
    REQUIRE(scene.Navigation().Rebuild());
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East));
}

TEST(NavTestActor_FieldsChangeTheQuery) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    const ObjectHandle end = scene.Place(East);
    REQUIRE(!start.IsNull() && !end.IsNull());

    // 비용 상한은 두 Actor의 거리에 배율을 곱한 것이다. 아래 끝이 배율을 이긴다.
    scene.Edit(start, [](NavTestActor& value) noexcept { value.costLimitFactor = 3.0f; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));
    scene.Edit(start, [](NavTestActor& value) noexcept { value.costLimitFactor = 0.5f; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Partial path: cost "));
    scene.Edit(start, [](NavTestActor& value) noexcept { value.minimumCostLimit = 1.0e6f; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));

    REQUIRE(scene.Move(end, Outside));
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West) == "No path");
    scene.Edit(start,
               [](NavTestActor& value) noexcept { value.requireNavigableEndLocation = false; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Partial path: cost "));
    REQUIRE(scene.Move(end, East));

    // 다각형을 모두 빼는 filter다.
    scene.Edit(start, [](NavTestActor& value) noexcept { value.filter.excludeFlags = 0xffff; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West) == "No start on the navmesh");
    scene.Edit(start, [](NavTestActor& value) noexcept { value.filter.excludeFlags = 0; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));

    // 투영하는 범위다. 투영하면 초록, 못 하면 붉은 화살표다.
    REQUIRE(scene.Move(start, West + Vec3d(0.0, 0.0, 200.0)));
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));
    CHECK(scene.HasLine(West, West, Color::Green(), QueryThickness));
    scene.Edit(start,
               [](NavTestActor& value) noexcept { value.queryExtent = Vec3d(50.0, 50.0, 20.0); });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West) == "No start on the navmesh");
    CHECK(scene.HasLine(West, West, Color::Red(), QueryThickness));
}

// 모서리에서 띄우면 꺾이는 점이 옮겨 가고 비용은 그대로다.
TEST(NavTestActor_MovesThePathAwayFromCorners) {
    TestScene scene;
    REQUIRE(scene.Open());
    REQUIRE(!scene.AddHole(Vec3d::Zero(), {}, WallHole).IsNull());
    REQUIRE(scene.Navigation().Rebuild());
    const ObjectHandle start = scene.Place(West, true);
    REQUIRE(!start.IsNull() && !scene.Place(East).IsNull());
    REQUIRE(scene.Frame());
    const Vec3d corner = scene.FirstPathPoint();
    REQUIRE(!NearFlat(corner, West) && !NearFlat(corner, East));
    scene.Edit(start, [](NavTestActor& value) noexcept { value.cornerOffset = 60.0f; });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(West).StartsWith("Path: cost "));
    CHECK(!NearFlat(scene.FirstPathPoint(), corner));
    scene.Edit(start, [](NavTestActor& value) noexcept { value.cornerOffset = 0.0f; });
    REQUIRE(scene.Frame());
    CHECK(NearFlat(scene.FirstPathPoint(), corner));
}

// 고른 agent의 navmesh에서 찾는다.
TEST(NavTestActor_UsesTheChosenAgent) {
    TestScene scene(WorldKind::Editor, R"({ "Navigation": { "supportedAgents": [
        { "name": "Walker" },
        { "name": "Jumper", "generation": { "maxSearchNodes": 4 } } ] } })");
    REQUIRE(scene.Open());
    const Vec3d corner(-2800.0, -2800.0, 0.0);
    const ObjectHandle start = scene.Place(corner, true);
    REQUIRE(!start.IsNull() && !scene.Place(Vec3d(2800.0, 2800.0, 0.0)).IsNull());
    // 레벨에 든 이름은 World pool의 것이다.
    NamePool* const names = scene.world->Objects().Names();
    REQUIRE(names != nullptr);
    const Result<Name> walker = names->TryIntern(StringView("Walker"));
    const Result<Name> jumper = names->TryIntern(StringView("Jumper"));
    REQUIRE(walker && jumper);
    scene.Edit(start,
               [&](NavTestActor& value) noexcept { value.agent.preferredAgent = jumper.Value(); });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(corner).EndsWith(" (out of search nodes)"));
    scene.Edit(start,
               [&](NavTestActor& value) noexcept { value.agent.preferredAgent = walker.Value(); });
    REQUIRE(scene.Frame());
    CHECK(scene.StatusAt(corner).StartsWith("Path: cost "));
}

TEST(NavTestActor_NoNavMeshAndFewNodes) {
    TestScene bare;
    REQUIRE(bare.ready && bare.AddWideFloor());
    REQUIRE(!bare.Place(West, true).IsNull() && !bare.Place(East).IsNull());
    REQUIRE(bare.Frame());
    CHECK(bare.StatusAt(West) == "No navmesh" && bare.StatusAt(East).IsEmpty());
    REQUIRE(bare.Navigation().Rebuild());
    REQUIRE(bare.Frame());
    CHECK(bare.HasStraightPath(West, East));

    TestScene few(WorldKind::Editor, R"({ "Navigation": { "supportedAgents": [
        { "name": "Walker", "generation": { "maxSearchNodes": 4 } } ] } })");
    REQUIRE(few.Open());
    REQUIRE(!few.Place(Vec3d(-2800.0, -2800.0, 0.0), true).IsNull());
    REQUIRE(!few.Place(Vec3d(2800.0, 2800.0, 0.0)).IsNull());
    REQUIRE(few.Frame());
    const StringView status = few.StatusAt(Vec3d(-2800.0, -2800.0, 0.0));
    CHECK(status.StartsWith("Partial path: cost ") && status.EndsWith(" (out of search nodes)"));
}

// 게임에서는 runInGame일 때만 돌고 그린다.
TEST(NavTestActor_RunsInGameOnRequest) {
    TestScene scene(WorldKind::Game);
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    REQUIRE(!start.IsNull() && !scene.Place(East).IsNull());
    REQUIRE(scene.Frame());
    CHECK(scene.DrawsNothing());
    scene.Edit(start, [](NavTestActor& value) noexcept { value.runInGame = true; });
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East));
    scene.Edit(start, [](NavTestActor& value) noexcept { value.runInGame = false; });
    REQUIRE(scene.Frame());
    CHECK(scene.DrawsNothing());
}

#if ROCKS_WITH_EDITOR_DATA
TEST(NavTestActor_HiddenActorIsNotDrawn) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    REQUIRE(!start.IsNull() && !scene.Place(East).IsNull());
    scene.Edit(start,
               [](NavTestActor& value) noexcept { value.SetTemporarilyHiddenInEditor(true); });
    REQUIRE(scene.Frame());
    CHECK(!scene.HasStraightPath(West, East) && scene.StatusAt(West).IsEmpty());
    // 숨기지 않은 짝은 그대로 보인다.
    CHECK(!scene.Lines().IsEmpty());
    scene.Edit(start,
               [](NavTestActor& value) noexcept { value.SetTemporarilyHiddenInEditor(false); });
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East));
}
#endif

TEST(NavTestActor_ActsAsInvoker) {
    TestScene scene;
    REQUIRE(scene.Open());
    NavigationWorldSubsystem& navigation = scene.Navigation();
    const ObjectHandle actor = scene.Place(West);
    REQUIRE(!actor.IsNull());
    REQUIRE(scene.Frame());
    CHECK(navigation.InvokerCount() == 0u);
    scene.Edit(actor, [](NavTestActor& value) noexcept { value.actsAsInvoker = true; });
    REQUIRE(scene.Frame());
    CHECK(navigation.InvokerCount() == 1u);

    // 쓸 수 없는 반경이면 옛 등록을 남기지 않는다. 고치면 다시 등록한다.
    scene.Edit(actor, [](NavTestActor& value) noexcept { value.invokerGenerationRadius = -1.0; });
    REQUIRE(scene.Frame());
    CHECK(navigation.InvokerCount() == 0u);
    scene.Edit(actor, [](NavTestActor& value) noexcept { value.invokerGenerationRadius = 1000.0; });
    REQUIRE(scene.Frame());
    CHECK(navigation.InvokerCount() == 1u);
    scene.Edit(actor, [](NavTestActor& value) noexcept { value.actsAsInvoker = false; });
    REQUIRE(scene.Frame());
    CHECK(navigation.InvokerCount() == 0u);

    scene.Edit(actor, [](NavTestActor& value) noexcept { value.actsAsInvoker = true; });
    REQUIRE(scene.Frame());
    REQUIRE(navigation.InvokerCount() == 1u);
    REQUIRE(scene.Destroy(actor));
    CHECK(navigation.InvokerCount() == 0u);
}

// 단계를 고르면 경로 대신 그 단계의 다각형과 node를 그린다.
TEST(NavTestActor_DrawsASearchStep) {
    TestScene scene;
    REQUIRE(scene.Open());
    const ObjectHandle start = scene.Place(West, true);
    REQUIRE(!start.IsNull() && !scene.Place(East).IsNull());
    REQUIRE(scene.Frame());
    // 두 점의 번호와 area다.
    CHECK(scene.PointLabelCount() == 2);

    scene.Edit(start, [](NavTestActor& value) noexcept { value.stepToDraw = 0; });
    REQUIRE(scene.Frame());
    CHECK(!scene.HasStraightPath(West, East));
    CHECK(scene.CountTriangles(OpenColor) > 0 && scene.CountTriangles(ClosedColor) == 0);
    CHECK(scene.PointLabelCount() == 1);
    scene.Edit(start, [](NavTestActor& value) noexcept {
        value.costDisplay = NavTestCostDisplay::Travelled;
    });
    REQUIRE(scene.Frame());
    bool zero = false;
    for (const DebugTextLabel& label : scene.Texts().Labels()) {
        zero = zero || scene.Texts().TextOf(label) == "0.00";
    }

    CHECK(zero);

    scene.Edit(start, [](NavTestActor& value) noexcept { value.stepToDraw = 1000; });
    REQUIRE(scene.Frame());
    const usize nodes = scene.PointLabelCount();
    CHECK(nodes > 2);
    CHECK(scene.CountTriangles(OpenColor) > 0 && scene.CountTriangles(ClosedColor) > 0);
    CHECK(scene.CountLines(Color::Red(), PathThickness) > 0);
    CHECK(scene.CountLines(Color::Red(), PathThickness) +
              scene.CountLines(Color::Blue(), PathThickness) ==
          nodes - 1);

    // 바뀐 node만 도드라진다.
    scene.Edit(start, [](NavTestActor& value) noexcept { value.showChanges = true; });
    REQUIRE(scene.Frame());
    usize marks = 0;
    for (const BatchedLine& line : scene.Lines().Lines()) {
        marks += line.color == Color::Green() && line.thickness == 0.0f &&
                         NearFlat(line.start, line.end) && line.end.z - line.start.z > 80.0
                     ? 1u
                     : 0u;
    }

    CHECK(marks > 0 && marks < nodes);

    // 가장 좋은 길을 끄면 찾은 경로를 그린다. 다각형도 따로 끈다.
    scene.Edit(start, [](NavTestActor& value) noexcept {
        value.showChanges = false;
        value.showBestPath = false;
        value.showSearchedPolygons = false;
    });
    REQUIRE(scene.Frame());
    CHECK(scene.HasStraightPath(West, East));
    CHECK(scene.Lines().Triangles().IsEmpty());
    CHECK(scene.CountLines(Color::Blue(), PathThickness) == nodes - 1);
}

TEST(NavTestActor_WallAndReadiness) {
    TestScene scene;
    REQUIRE(scene.Open());
    const Vec3d nearWall(2500.0, 300.0, 0.0);
    const ObjectHandle actor = scene.Place(nearWall);
    REQUIRE(!actor.IsNull());
    REQUIRE(scene.Frame());
    CHECK(scene.CountLines(Orange, QueryThickness) == 0);
    const usize greenBefore = scene.CountLines(Color::Green(), 0.0f);
    const usize redBefore = scene.CountLines(Color::Red(), 0.0f);
    CHECK(redBefore == 0);
    scene.Edit(actor, [](NavTestActor& value) noexcept {
        value.showDistanceToWall = true;
        value.showDataReadyInRadius = true;
        value.dataReadyRadius = 500.0f;
    });
    REQUIRE(scene.Frame());
    REQUIRE(scene.CountLines(Orange, QueryThickness) == 1);
    for (const BatchedLine& line : scene.Lines().Lines()) {
        if (line.color == Orange && line.thickness == QueryThickness) {
            CHECK(NearFlat(line.start, nearWall) && line.end.x > 2900.0 && line.end.x < 3000.0);
        }
    }

    CHECK(scene.CountLines(Color::Green(), 0.0f) > greenBefore);
    CHECK(scene.CountLines(Color::Red(), 0.0f) == 0);
    // 지은 경계의 밖까지 닿는다.
    scene.Edit(actor, [](NavTestActor& value) noexcept { value.dataReadyRadius = 5000.0f; });
    REQUIRE(scene.Frame());
    CHECK(scene.CountLines(Color::Green(), 0.0f) == greenBefore);
    CHECK(scene.CountLines(Color::Red(), 0.0f) > 0);
}

// 끝까지 가면 초록, 막히면 빨강, 높이가 다른 바닥에서 끝나면 주황이다.
TEST(NavTestActor_TargetQueries) {
    TestScene scene;
    REQUIRE(scene.ready);
    const Vec3d shelf(1500.0, 1500.0, 250.0);
    REQUIRE(scene.AddBox(shelf, Vec3d(300.0, 300.0, SlabHalfZ)));
    REQUIRE(!scene.AddHole(Vec3d::Zero(), {}, WallHole).IsNull());
    REQUIRE(scene.Open());
    const ObjectHandle actor = scene.Place(West);
    auto target = scene.world->SpawnActor<NavTestActor>(
        SpawnParams::At(Transform(Quatd::Identity(), North, Vec3d(1.0, 1.0, 1.0))));
    REQUIRE(!actor.IsNull() && target);
    scene.Edit(actor, [&](NavTestActor& value) noexcept {
        value.queryTarget = WeakObjectRef<Actor>(target.Value());
        value.showRaycastToTarget = true;
        value.showDataReadyToTarget = true;
        value.dataReadyRadius = 100.0f;
    });
    REQUIRE(scene.Frame());
    CHECK(scene.HasLine(West, North, Color::Green(), QueryThickness));
    CHECK(scene.CountLines(Color::Red(), 0.0f) == 0);

    REQUIRE(scene.Move(target.Value(), East));
    REQUIRE(scene.Frame());
    CHECK(scene.HasLine(West, East, Color::Red(), QueryThickness));
    // 막힌 자리의 구다.
    CHECK(scene.CountLines(Color::Red(), 0.0f) > 0);

    REQUIRE(scene.Move(actor, Vec3d(1500.0, 300.0, 0.0)));
    REQUIRE(scene.Move(target.Value(), shelf));
    REQUIRE(scene.Frame());
    CHECK(scene.HasLine(Vec3d(1500.0, 300.0, 0.0), shelf, Orange, QueryThickness));

    REQUIRE(scene.Destroy(target.Value()));
    REQUIRE(scene.Frame());
    CHECK(scene.CountLines(Orange, QueryThickness) == 0);
}

// Subsystem이 없는 World에서도 놓고 지울 수 있다.
TEST(NavTestActor_WorldWithoutTheSubsystem) {
    AttachFixture fixture(DebugDrawWorld{.kind = WorldKind::Editor});
    REQUIRE(fixture.ready);
    auto actor = fixture.world->SpawnActor<NavTestActor>();
    REQUIRE(actor);
    REQUIRE(fixture.world->UpdateEditorFrame(FrameSeconds));
    REQUIRE(fixture.world->DestroyActor(actor.Value()));
    REQUIRE(fixture.world->Settle());
}

} // namespace rocks::test::nav_test_actor_tests_file
