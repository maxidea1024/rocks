#include "AiDebuggerTestSupport.h"

#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionComponent.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.h>
#include <Ai/Perception/AiSenseConfigSight.generated.h>
#include <Ai/Perception/AiSenseConfigSight.h>
#include <Ai/Perception/AiSenseConfigTeam.generated.h>
#include <Ai/Perception/AiSenseConfigTeam.h>
#include <Ai/Perception/AiSenseSight.h>
#include <Physics/PhysicsWorldSubsystem.h>

// 게임플레이 디버거의 Perception 항목과 PerceptionSystem 항목의 시험이다(Docs/Design/AiRuntime
// 15.5절, 15.6절).
namespace rocks::test::ai_bt_run::bt_move_test::ai_perception_debugger_tests_file {

namespace {

using ai_debugger_test::DebuggerPanel;
using Shape = GameplayDebuggerShapeKind;

constexpr int SettleFrames = 3;
constexpr float ShortMaxAge = 0.5f;
constexpr int ExpireFrames = 60;
constexpr Color LoseSightColor(255, 110, 199);
const Vec3d Noise(500.0, 0.0, 0.0);

struct PerceptionFixture : MoveFixture {
    PerceptionFixture() noexcept {
        senses[0] = PhysicsWorldSubsystem::Type();
        senses[1] = AiPerceptionSystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(senses);
    }

    WorldSubsystemType senses[2];
};

AiSenseConfigSight Sight() noexcept {
    AiSenseConfigSight sight;
    sight.detectionByAffiliation.detectNeutrals = true;
    return sight;
}

AiSenseConfigHearing Hearing(float maxAge = 0.0f) noexcept {
    AiSenseConfigHearing hearing;
    hearing.maxAge = maxAge;
    // 팀을 정하지 않은 둘은 같은 팀이다.
    hearing.detectionByAffiliation.detectFriendlies = true;
    return hearing;
}

// actor에 perception component를 붙이고 설정들을 넣는다.
template <class... Configs>
ObjectHandle AddPerception(World& world, ObjectHandle actor, const Configs&... configs) noexcept {
    const auto added = world.AddComponent<AiPerceptionComponent>(actor);
    if (!added) {
        return {};
    }

    const auto set = world.With<AiPerceptionComponent>(
        added.Value(), [&](AiPerceptionComponent& value) noexcept {
            return (value.ConfigureSense(configs).IsOk() && ...);
        });
    return set && set.Value() ? added.Value() : ObjectHandle();
}

} // namespace

// 자극마다 점, 글, 선 둘을 그린다. 만료된 자극은 빠진다.
TEST(AiPerceptionDebugger_DrawsStimuli) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent listener = SpawnMoveAgent(world, Vec3d());
    const MoveAgent source = SpawnMoveAgent(world, Noise);
    const ObjectHandle perception = AddPerception(world, listener.ai, Hearing(ShortMaxAge));
    REQUIRE(!perception.IsNull() && !source.pawn.IsNull());
    fixture.Frames(1);
    REQUIRE(world.With<Actor>(source.pawn,
                              [](Actor& actor) noexcept { return actor.MakeNoise(1.0f); }));
    fixture.Frames(SettleFrames);

    DebuggerPanel panel("Perception");
    panel.Collect(world, listener.pawn);
    struct Heard {
        Vec3d stimulus;
        Vec3d receiver;
        double age = 0.0;
        double strength = 0.0;
        bool isKnown = false;
    };
    const auto heard =
        world.With<AiPerceptionComponent>(perception, [&](AiPerceptionComponent& value) noexcept {
            const AiActorPerceptionInfo* const info = value.ActorInfo(source.pawn);
            if (info != nullptr) {
                for (const AiStimulus& stimulus : info->lastSensedStimuli) {
                    if (stimulus.IsValid() && !stimulus.IsExpired()) {
                        return Heard{.stimulus = stimulus.stimulusLocation,
                                     .receiver = stimulus.receiverLocation,
                                     .age = stimulus.Age(),
                                     .strength = stimulus.strength,
                                     .isKnown = true};
                    }
                }
            }

            return Heard();
        });
    REQUIRE(heard && heard.Value().isKnown);
    const Heard& noise = heard.Value();
    REQUIRE(panel.CountShapes(Shape::Point) == 1 && panel.CountShapes(Shape::Segment) == 2);
    const Color hearingColor = Hearing().debugColor;
    const GameplayDebuggerShape& point = *panel.Shape(Shape::Point, 0);
    CHECK(point.location == noise.stimulus + Vec3d(0.0, 0.0, 30.0));
    CHECK(point.radius == 30.0f && point.color == hearingColor);
    REQUIRE(panel.report.Texts().Labels().Size() == 1);
    char expected[128];
    FixedStringBuilder text(expected);
    text.AppendFormat("Hearing: {:.2f} age: {:.2f}", noise.strength, noise.age);
    CHECK(panel.report.Texts().TextOf(panel.report.Texts().Labels()[0]) == text.View());
    const GameplayDebuggerShape& sensed = *panel.Shape(Shape::Segment, 0);
    CHECK(sensed.location == noise.receiver && sensed.extent == noise.stimulus);
    CHECK(sensed.color == hearingColor);
    const GameplayDebuggerShape& owner = *panel.Shape(Shape::Segment, 1);
    const auto location =
        world.With<Actor>(source.pawn, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    REQUIRE(location);
    CHECK(owner.location == location.Value() && owner.extent == noise.stimulus);
    CHECK(owner.color == Color::Black());

    fixture.Frames(ExpireFrames);
    panel.Collect(world, listener.pawn);
    CHECK(panel.CountShapes(Shape::Point) == 0 && panel.report.Texts().Labels().IsEmpty());
    CHECK(panel.LineCount() == 1);
}

// 감각의 설정마다 글과 도형이 있다. 설명을 따로 두지 않은 설정은 이름과 색만 나온다.
TEST(AiPerceptionDebugger_DescribesConfigs) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, Vec3d());
    // 플레이어의 Pawn을 보면 그 자극의 선이 섞인다.
    AiSenseConfigSight sight;
    sight.nearClippingRadius = 100.0f;
    sight.pointOfViewBackwardOffset = 50.0f;
    AiSenseConfigTeam team;
    team.debugColor = Color(1, 2, 3);
    const ObjectHandle perception = AddPerception(world, agent.ai, sight, Hearing(), team);
    REQUIRE(!perception.IsNull());
    fixture.Frames(1);

    DebuggerPanel panel("Perception");
    panel.Collect(world, agent.pawn);
    REQUIRE(panel.LineCount() == 3);
    CHECK(panel.Says(0, "Sight: color, sight range: {:.2f}, lose range: {:.2f}", sight.sightRadius,
                     sight.loseSightRadius));
    CHECK(panel.RunColor(0, "color") == sight.debugColor);
    CHECK(panel.Says(1, "Hearing: color, range: {:.2f}", Hearing().hearingRange));
    CHECK(panel.RunColor(1, "color") == Hearing().debugColor);
    CHECK(panel.Says(2, "Team: color"));
    CHECK(panel.RunColor(2, "color") == Color(1, 2, 3));

    Vec3d eyes;
    Vec3d forward;
    const auto view =
        world.With<AiPerceptionComponent>(perception, [&](AiPerceptionComponent& value) noexcept {
            return value.LocationAndDirection(eyes, forward);
        });
    REQUIRE(view && view.Value());
    REQUIRE(panel.CountShapes(Shape::Cylinder) == 3);
    const GameplayDebuggerShape& lose = *panel.Shape(Shape::Cylinder, 0);
    const GameplayDebuggerShape& see = *panel.Shape(Shape::Cylinder, 1);
    const GameplayDebuggerShape& hear = *panel.Shape(Shape::Cylinder, 2);
    CHECK(lose.location == eyes && lose.radius == sight.loseSightRadius);
    CHECK(lose.color == LoseSightColor);
    CHECK(see.location == eyes && see.radius == sight.sightRadius && see.color == Color::Green());
    CHECK(hear.radius == Hearing().hearingRange && hear.color == Color::Yellow());

    // 시야각의 선 셋은 뒤로 민 꼭짓점에서 뻗고, 가까운 쪽을 두 선으로 잇는다.
    REQUIRE(panel.CountShapes(Shape::Segment) == 5);
    const Vec3d apex = eyes - forward * 50.0;
    const double angle = math::DegreesToRadians(double{sight.peripheralVisionAngleDegrees});
    for (usize index = 0; index < 3; ++index) {
        const GameplayDebuggerShape& ray = *panel.Shape(Shape::Segment, index);
        const Vec3d start = ray.location - apex;
        const Vec3d end = ray.extent - apex;
        CHECK(math::Abs(start.Length() - 100.0) < 1.0e-6);
        CHECK(math::Abs(end.Length() - (double{sight.loseSightRadius} + 50.0)) < 1.0e-6);
        const double expected = index == 1 ? 1.0 : math::Cos(angle);
        CHECK(math::Abs(Dot(end, forward) / end.Length() - expected) < 1.0e-6);
    }

    // 왼쪽과 오른쪽은 서로 반대다.
    CHECK(Cross(forward, panel.Shape(Shape::Segment, 0)->extent - apex).z < 0.0);
    CHECK(Cross(forward, panel.Shape(Shape::Segment, 2)->extent - apex).z > 0.0);

    // 가까운 쪽을 자르지 않으면 잇는 선이 없다.
    REQUIRE(
        world.With<AiPerceptionComponent>(perception, [](AiPerceptionComponent& value) noexcept {
            return value.ConfigureSense(AiSenseConfigSight());
        }));
    panel.Collect(world, agent.pawn);
    CHECK(panel.CountShapes(Shape::Segment) == 3);
}

// component는 AiController에 걸린 것, 대상의 것, Controller의 것 차례로 찾는다.
TEST(AiPerceptionDebugger_FindsTheComponent) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, Vec3d());
    DebuggerPanel panel("Perception");
    panel.Collect(world, agent.pawn);
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Perception component: none"));

    REQUIRE(!AddPerception(world, agent.pawn, Hearing()).IsNull());
    panel.Collect(world, agent.pawn);
    CHECK(panel.LineCount() == 1 && panel.FindLine("Hearing: ") == 0);

    const ObjectHandle own = AddPerception(world, agent.ai, Sight());
    REQUIRE(!own.IsNull());
    panel.Collect(world, agent.pawn);
    CHECK(panel.LineCount() == 1 && panel.FindLine("Sight: ") == 0);

    // component가 파괴되면 다음 차례의 것이다.
    REQUIRE(world.DestroyComponent(own));
    fixture.Frames(1);
    panel.Collect(world, agent.pawn);
    CHECK(panel.LineCount() == 1 && panel.FindLine("Hearing: ") == 0);

    // Pawn이 아닌 대상은 그 Actor의 것이다.
    const ObjectHandle tower = SpawnMarker(world, Noise);
    REQUIRE(!tower.IsNull());
    panel.Collect(world, tower);
    CHECK(panel.Says(0, "Perception component: none"));
    REQUIRE(!AddPerception(world, tower, Hearing()).IsNull());
    panel.Collect(world, tower);
    CHECK(panel.LineCount() == 1 && panel.FindLine("Hearing: ") == 0);
    REQUIRE(panel.CountShapes(Shape::Cylinder) == 1);
    CHECK(panel.Shape(Shape::Cylinder, 0)->location == Noise);
}

// 대상이 없어도 듣는 수와 만들어진 감각이 나온다.
TEST(AiPerceptionDebugger_DescribesTheSystem) {
    PerceptionFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    DebuggerPanel panel("PerceptionSystem");
    panel.Collect(world, ObjectHandle());
    CHECK(panel.LineCount() == 1 && panel.Says(0, "0 Listeners"));

    const MoveAgent watcher = SpawnMoveAgent(world, Vec3d());
    const MoveAgent target = SpawnMoveAgent(world, Vec3d(1000.0, 0.0, 0.0));
    REQUIRE(!target.pawn.IsNull());
    REQUIRE(!AddPerception(world, watcher.ai, Sight(), Hearing()).IsNull());
    fixture.Frames(SettleFrames);
    const AiPerceptionSystem& system = *world.GetSubsystem<AiPerceptionSystem>();
    const auto* const sight = static_cast<const AiSenseSight*>(system.SenseInstance(0));
    REQUIRE(sight != nullptr);
    const uint64 inRange = sight->InRangeQueryCount();
    const uint64 outOfRange = sight->OutOfRangeQueryCount();
    CHECK(inRange >= 1);
    panel.Collect(world, ObjectHandle());
    CHECK(panel.LineCount() == 3 && panel.Says(0, "1 Listeners"));
    CHECK(panel.Says(1, "Sight: {} Targets, {} Queries (InRange: {}, OutOfRange: {})",
                     static_cast<uint64>(sight->TargetCount()), inRange + outOfRange, inRange,
                     outOfRange));
    CHECK(panel.Says(2, "Hearing"));
}

// 감각 시스템이 없는 World다.
TEST(AiPerceptionDebugger_NeedsTheSystem) {
    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, Vec3d());
    DebuggerPanel component("Perception");
    component.Collect(world, agent.pawn);
    CHECK(component.LineCount() == 1 && component.Says(0, "Perception component: none"));
    DebuggerPanel system("PerceptionSystem");
    system.Collect(world, ObjectHandle());
    CHECK(system.LineCount() == 1 && system.Says(0, "Perception system: none"));
}

} // namespace rocks::test::ai_bt_run::bt_move_test::ai_perception_debugger_tests_file
