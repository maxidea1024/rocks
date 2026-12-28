#include "../Private/IkGoalRecorder.h"
#include "IkRigComponentTestScene.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>

#if ROCKS_DEBUG_DRAWING

// 목표의 디버그 표시다(Docs/Design/IkRig 5.3·5.5절).
namespace ik_rig_component_draw_tests {

using namespace ik_rig_component_test;

constexpr Vec3d Place(12.0, 5.0, 7.0);
// 상자의 모서리 열둘, 본까지의 선, 축 셋이다.
constexpr usize LinesPerGoal = 16;
constexpr double HalfBox = 8.0;
constexpr double AxisLength = 16.0;
constexpr StringView UnusedNobody = "Unused IK goals: nobody";

// start에서 end까지의 선이 있는지다.
bool HasLine(Span<const BatchedLine> lines, const Vec3d& start, const Vec3d& end,
             Color color) noexcept {
    for (const BatchedLine& line : lines) {
        if (IsNear(line.start, start) && IsNear(line.end, end) && line.color == color) {
            return true;
        }
    }

    return false;
}

struct DrawScene : ComponentScene {
    explicit DrawScene(bool draws = true) noexcept {
        rig = ready ? AddRig(actor) : ObjectHandle{};
        ready = ready && !rig.IsNull() && DrawGoals(rig, draws);
    }

    ObjectHandle rig;
};

TEST(IkRigComponent_DrawsItsGoals) {
    DrawScene scene(false);
    REQUIRE(scene.ready);
    // 반만 간 목표라 상자, 축, 본의 자리가 서로 다르다. 솔버는 상자의 자리로 옮긴다.
    IkGoal goal = scene.GoalAt("hand", Place);
    goal.positionAlpha = 0.5f;
    REQUIRE(scene.SetGoal(scene.rig, goal));
    scene.Frame();
    CHECK(scene.Lines().IsEmpty() && scene.Texts().IsEmpty());

    REQUIRE(scene.DrawGoals(scene.rig, true));
    scene.Frame();
    const Vec3d half = (Place + ReferenceArm) * 0.5;
    const Span<const BatchedLine> lines = scene.Lines();
    CHECK(lines.Size() == LinesPerGoal);
    CHECK(HasLine(lines, Place, half, Color::Yellow()));
    CHECK(HasLine(lines, Place, Place + Vec3d(AxisLength, 0.0, 0.0), Color::Red()));
    CHECK(HasLine(lines, Place, Place + Vec3d(0.0, AxisLength, 0.0), Color::Green()));
    CHECK(HasLine(lines, Place, Place + Vec3d(0.0, 0.0, AxisLength), Color::Blue()));
    usize corners = 0;
    for (const BatchedLine& line : lines) {
        const Vec3d offset = line.start - half;
        corners += math::Abs(math::Abs(offset.x) - HalfBox) < PlaceTolerance &&
                           math::Abs(math::Abs(offset.y) - HalfBox) < PlaceTolerance &&
                           math::Abs(math::Abs(offset.z) - HalfBox) < PlaceTolerance
                       ? 1
                       : 0;
        CHECK(line.depthGroup == DebugDepthGroup::Foreground);
    }

    CHECK(corners == LinesPerGoal - 4);
    const DebugTextLabel* const label = scene.Label("hand");
    REQUIRE(label != nullptr);
    CHECK(IsNear(label->location, half) && label->color == Color::Yellow());
    CHECK(scene.Texts().Labels().Size() == 1);

    // 끄면 바로 사라진다.
    REQUIRE(scene.DrawGoals(scene.rig, false));
    CHECK(scene.Lines().IsEmpty() && scene.Texts().IsEmpty());
}

// 월드의 자리로 그린다. 꺼진 목표는 회색이고 지운 목표는 그리지 않는다.
TEST(IkRigComponent_DrawsGoalsWhereTheMeshIs) {
    DrawScene scene;
    REQUIRE(scene.ready);
    const Vec3d moved(100.0, 0.0, 0.0);
    const Quatd turned = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.mesh, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetWorldLocationAndRotation(moved, turned);
    }));
    IkGoal goal = scene.GoalAt("hand", Place);
    REQUIRE(scene.SetGoal(scene.rig, goal));
    scene.Frame();
    const Vec3d place = moved + turned.RotateVector(Place);
    CHECK(HasLine(scene.Lines(), place, place, Color::Yellow()));
    CHECK(HasLine(scene.Lines(), place, place + Vec3d(0.0, AxisLength, 0.0), Color::Red()));

    goal.isEnabled = false;
    REQUIRE(scene.SetGoal(scene.rig, goal));
    scene.Frame();
    const DebugTextLabel* const label = scene.Label("hand");
    REQUIRE(label != nullptr);
    CHECK(label->color == Color(128, 128, 128, 255));
    // 솔버는 꺼진 목표를 보지 않으므로 본은 제자리다.
    CHECK(HasLine(scene.Lines(), place, moved + turned.RotateVector(ReferenceArm),
                  Color(128, 128, 128, 255)));

    CHECK(scene.ClearGoal(scene.rig, "hand"));
    CHECK(scene.Lines().IsEmpty() && scene.Texts().IsEmpty());
}

// 질의는 기록하지 않는다. 묻는 동안 목표를 바꿔도 화면의 것이 그대로다.
TEST(IkRigComponent_QueriesDrawNothing) {
    DrawScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("hand", Place)));
    scene.Frame();
    const Vec3d other(1.0, 2.0, 3.0);
    REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("hand", other)));
    CHECK(IsNear(Vec3d(scene.Ask(ArmBone)), other));
    CHECK(HasLine(scene.Lines(), Place, Place, Color::Yellow()));
}

// 메시에 없는 본을 따라가는 목표는 쓰이지 않으므로 회색이다.
TEST(IkRigComponent_DrawsGoalsWithoutTheirSourceInGray) {
    DrawScene scene;
    REQUIRE(scene.ready);
    IkGoal goal = scene.GoalAt("hand", Place);
    goal.sourceBone = scene.N("nothing");
    REQUIRE(scene.SetGoal(scene.rig, goal));
    scene.Frame();
    const DebugTextLabel* const label = scene.Label("hand");
    REQUIRE(label != nullptr);
    CHECK(label->color == Color(128, 128, 128, 255) && IsNear(label->location, ReferenceArm));
}

TEST(IkRigComponent_DrawsEveryGoalByConsoleVariable) {
    DrawScene scene(false);
    REQUIRE(scene.ready);
    config::ConfigContext& context = *scene.settings.context;
    REQUIRE((context.CompleteStartup() && scene.SetGoal(scene.rig, scene.GoalAt("hand", Place))));
    const auto run = [&](StringView line) noexcept {
        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = context.ExecuteConsoleLine(line, {});
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               context.Sync().IsOk();
    };
    const auto isDrawing = [](const IkRigComponent& c) noexcept { return c.IsDrawingGoals(); };
    CHECK(!scene.With<IkRigComponent>(scene.rig, isDrawing));
    REQUIRE(run("animation.ik_rig.draw_goals true"));
    CHECK(scene.With<IkRigComponent>(scene.rig, isDrawing));
    scene.Frame();
    CHECK(scene.Lines().Size() == LinesPerGoal);
    REQUIRE(run("animation.ik_rig.draw_goals false"));
    CHECK(scene.Lines().IsEmpty());
}

// 1초 동안 풀리지 않은 목표만 이름을 적는다. 매 프레임 지우고 다시 주어도 같다.
TEST(IkRigComponent_NamesTheGoalsNobodyUses) {
    DrawScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("hand", Place)));
    REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("nobody", Place)));
    scene.Frame();
    CHECK(scene.Label("hand") != nullptr);
    CHECK(scene.Label(UnusedNobody) == nullptr);
    for (int frame = 0; frame < ExpiryFrames; ++frame) {
        CHECK(scene.With<IkRigComponent>(scene.rig, [](IkRigComponent& c) noexcept {
            c.ClearGoals();
            return true;
        }));
        REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("hand", Place)));
        REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("nobody", Place)));
        scene.Frame();
        (void)scene.Texts();
    }

    const DebugTextLabel* const label = scene.Label(UnusedNobody);
    REQUIRE(label != nullptr);
    CHECK(label->color == Color::Red() && IsNear(label->location, Vec3d::Zero()));
    CHECK(scene.Label("hand") != nullptr && scene.Texts().Labels().Size() == 2);

    CHECK(scene.ClearGoal(scene.rig, "nobody"));
    CHECK(scene.Label(UnusedNobody) == nullptr);
}

// 노드가 더 풀지 않으면 기록이 1초 뒤에 사라지고, 그 목표는 쓰이지 않은 것이 된다. World가 멈추면
// 마지막 모습이 남는다.
TEST(IkRigComponent_ForgetsOldDrawings) {
    DrawScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetGoal(scene.rig, scene.GoalAt("hand", Place)));
    scene.Frame();
    scene.world->Clock().SetPaused(true);
    scene.Frame(ExpiryFrames);
    CHECK(scene.Lines().Size() == LinesPerGoal);
    CHECK(scene.Label("hand") != nullptr);

    scene.world->Clock().SetPaused(false);
    REQUIRE(scene.world->DestroyComponent(scene.mesh));
    scene.Frame(2);
    CHECK(scene.Lines().Size() == LinesPerGoal);
    for (int frame = 0; frame < ExpiryFrames; ++frame) {
        scene.Frame();
        // 기록이 사라지는 프레임에 바로 쓰이지 않은 목표가 된다.
        CHECK(scene.Lines().IsEmpty() == (scene.Label("Unused IK goals: hand") != nullptr));
    }

    CHECK(scene.Lines().IsEmpty());
    CHECK(scene.Label("Unused IK goals: hand") != nullptr);
}

// 노드마다 마지막 것만 남고, 메모리가 없으면 버린다.
TEST(IkGoalRecorder_KeepsTheLastRecordsOfEachNode) {
    SystemAllocator memory;
    test::NFailAllocator allocator(memory);
    NamePool names(memory);
    REQUIRE(names.Initialize());
    const auto recordOf = [&](StringView goal) noexcept {
        detail::IkGoalRecord record;
        record.goal = names.TryIntern(goal).Value();
        return record;
    };
    const int nodes[2] = {};
    detail::IkGoalRecorder recorder(allocator);
    recorder.SetTime(1.0);
    recorder.Begin(&nodes[0]);
    recorder.Add(recordOf("a"));
    recorder.Add(recordOf("b"));
    recorder.Begin(&nodes[1]);
    recorder.Add(recordOf("a"));
    CHECK(recorder.Records().Size() == 3);
    recorder.Begin(&nodes[0]);
    recorder.Add(recordOf("c"));
    CHECK(recorder.Records().Size() == 2);

    // 다른 노드가 풀 때 오래된 것을 버린다.
    recorder.SetTime(2.0);
    recorder.Begin(&nodes[0]);
    CHECK(recorder.Records().Size() == 1);
    recorder.SetTime(2.5);
    recorder.Begin(&nodes[0]);
    CHECK(recorder.Records().IsEmpty());

    detail::IkGoalRecorder starved(allocator);
    starved.Begin(&nodes[0]);
    allocator.FailFromAttempt(1);
    starved.Add(recordOf("a"));
    CHECK(starved.Records().IsEmpty());
    allocator.DisableFailure();
    starved.Add(recordOf("a"));
    CHECK(starved.Records().Size() == 1);
}

} // namespace ik_rig_component_draw_tests

#endif
