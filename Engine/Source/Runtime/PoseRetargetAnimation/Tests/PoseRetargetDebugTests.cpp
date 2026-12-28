#include "../Private/PoseRetargetDebugView.h"
#include "RetargetWorldTestScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 리타깃의 디버그 표시다(Docs/Design/PoseRetarget 5.3절).
namespace pose_retarget_debug_tests {

using namespace pose_retarget_world_test;
using pose_retarget_node_test::RetargetNodeOptions;
using pose_retarget_node_test::RetargetNodeScene;

// --- 노드가 보이는 것 ---

// 마지막 평가에서 옮기지 않은 까닭이다. 옮겼으면 nullptr이다.
const char* ReasonOf(const RetargetNodeScene& scene) noexcept {
    const char* reason = nullptr;
    uint32 count = 0;
    scene.graph->ForEachDebugView<PoseRetargetDebugView>(
        [&](const PoseRetargetDebugView& view) noexcept {
            reason = view.restReason;
            ++count;
        });
    CHECK(count == 1);
    return reason;
}

bool Says(const RetargetNodeScene& scene, StringView reason) noexcept {
    const char* const found = ReasonOf(scene);
    return found != nullptr && StringView(found) == reason;
}

TEST(PoseRetargetDebug_NodesSayWhyTheyRest) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    RetargetNodeOptions options;
    options.maxLod = 0;
    REQUIRE(scene.StartNode(options));
    AnimationGraphStep step;
    step.deltaSeconds = FrameSeconds;
    REQUIRE(scene.Update(step));
    CHECK(Says(scene, "it has not been evaluated"));
    REQUIRE(scene.EvaluateWith({}));
    CHECK(Says(scene, "the mesh is not attached to a skeletal mesh"));
    REQUIRE((scene.Update(step) && scene.Follow()));
    CHECK(ReasonOf(scene) == nullptr);

    // 읽는 중인 메시다.
    REQUIRE(scene.Update(step));
    REQUIRE(scene.EvaluateFrom({}));
    CHECK(Says(scene, "the source mesh is not loaded"));
    step.lod = 1;
    REQUIRE((scene.Update(step) && scene.Follow()));
    CHECK(Says(scene, "the mesh is past the LOD limit of the node"));

    // 자세를 묻기만 하면 보이던 것이 그대로다.
    AnimationGraphEvaluation query;
    query.isQuery = true;
    step.lod = 0;
    REQUIRE((scene.Update(step) && scene.Follow()));
    REQUIRE(scene.EvaluateWith(query));
    CHECK(ReasonOf(scene) == nullptr);
}

#if ROCKS_DEBUG_DRAWING

// --- World에 그리는 것 ---

using Reason = RetargetRunInfo::RestReason;

constexpr Color SourceColor(160, 160, 160, 255);
constexpr Color DisabledColor(128, 128, 128, 255);
constexpr double AxisLength = 14.0;
constexpr double HalfBox = 6.0;
constexpr usize LinesPerGoal = 15;
constexpr double TextLift = 20.0;

bool HasLine(Span<const BatchedLine> lines, const Vec3d& start, const Vec3d& end,
             Color color) noexcept {
    for (const BatchedLine& line : lines) {
        if (IsNear(line.start, start) && IsNear(line.end, end) && line.color == color) {
            return true;
        }
    }

    return false;
}

// 뼈대마다 본이 둘이라 선이 하나다.
bool HasSkeletons(Span<const BatchedLine> lines, const Vec3d& arm,
                  const Transform3d& mesh = Transform3d::Identity()) noexcept {
    return HasLine(lines, mesh.TransformPoint(Vec3d::Zero()), mesh.TransformPoint(arm),
                   SourceColor) &&
           HasLine(lines, mesh.TransformPoint(FollowStep::Shift),
                   mesh.TransformPoint(arm + FollowStep::Shift), Color(255, 255, 0, 255));
}

struct DebugScene : GivenScene {
    explicit DebugScene(const TargetOptions& chosen = GivenMesh, bool draws = true) noexcept
        : GivenScene(chosen) {
        if (ready) {
            Draw(retarget, draws);
            MoveSource(Places[0]);
            Frame();
        }
    }

    void Draw(ObjectHandle component, bool draws) noexcept {
        Change(component, [&](PoseRetargetComponent& c) noexcept { c.SetDrawsRetarget(draws); });
    }

    usize LabelCount() noexcept {
        return Texts().Labels().Size();
    }

    bool DrawsNothing() noexcept {
        return Lines().IsEmpty() && LabelCount() == 0;
    }

    void AddGoal(StringView name, const Vec3d& place, bool isEnabled, bool isPlanted) noexcept {
        RetargetRunInfo::Goal goal;
        goal.name = N(name);
        goal.position = place;
        goal.isEnabled = isEnabled;
        goal.isPlanted = isPlanted;
        CHECK(log.shown.goals.TryPushBack(goal));
    }
};

TEST(PoseRetargetDebug_DrawsTheMeshOfTheComponent) {
    DebugScene scene(GivenMesh, false);
    REQUIRE(scene.ready);
    // 값을 받지만 그리라고 하지 않은 메시다.
    const ObjectHandle other = scene.AddTarget(GivenMesh);
    scene.SetSource(scene.AddRetarget(scene.OwnerOf(other)), scene.body);
    scene.Frame(2);
    CHECK(scene.DrawsNothing());

    scene.Draw(scene.retarget, true);
    CHECK(scene.Lines().Size() == 2);
    CHECK(HasSkeletons(scene.Lines(), Places[0]));
    for (const BatchedLine& line : scene.Lines()) {
        CHECK(line.depthGroup == DebugDepthGroup::Foreground);
    }

    const DebugTextLabel* const label = scene.Label("HeroToGoblin");
    REQUIRE(label != nullptr);
    CHECK((label->color == Color::White() && label->anchor == DebugTextAnchor::BottomCenter));
    // 가장 높은 본은 arm이다.
    const double top = Places[0].z + FollowStep::Shift.z + TextLift;
    CHECK(IsNear(label->location, Vec3d(0.0, 0.0, top)));
    CHECK(scene.LabelCount() == 1);

    // 대상 메시가 있는 자리에 그린다.
    const auto quarter = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>);
    REQUIRE(quarter);
    const Transform3d turned(quarter.Value(), Vec3d(100.0, 50.0, 0.0), Vec3d::One());
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.target, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetWorldLocationAndRotation(turned.translation, turned.rotation);
    }));
    scene.MoveSource(Places[1]);
    CHECK(HasSkeletons(scene.Lines(), Places[1], turned));

    scene.Draw(scene.retarget, false);
    CHECK(scene.DrawsNothing());
}

// 콘솔 변수는 컴포넌트가 없는 메시도 그리고, 컴포넌트가 그리라고 한 메시를 두 번 그리지 않는다.
TEST(PoseRetargetDebug_DrawsEveryMeshByConsoleVariable) {
    DebugScene scene;
    REQUIRE(scene.ready);
    // 대상의 그래프를 함께 쓰므로 원본은 컴포넌트가 줘야 한다. 없으면 까닭만 적는다.
    (void)scene.AddTarget(GivenMesh);
    scene.Frame(2);
    CHECK((scene.Lines().Size() == 2 && scene.LabelCount() == 1));
    REQUIRE(scene.RunConsole("animation.pose_retarget.draw true"));
    CHECK((scene.Lines().Size() == 2 && scene.LabelCount() == 2));
    CHECK(scene.Label("HeroToGoblin\nNot running: no component gives it a source mesh") != nullptr);
    scene.Draw(scene.retarget, false);
    CHECK((HasSkeletons(scene.Lines(), Places[0]) && scene.LabelCount() == 2));
    REQUIRE(scene.RunConsole("animation.pose_retarget.draw false"));
    CHECK(scene.DrawsNothing());
}

TEST(PoseRetargetDebug_DrawsAttachedMeshes) {
    WorldScene scene;
    REQUIRE((scene.ready && scene.Attach(scene.target, scene.body)));
    REQUIRE(scene.RunConsole("animation.pose_retarget.draw true"));
    scene.Frame();
    scene.MoveSource(Places[0]);
    CHECK((scene.Lines().Size() == 2 && HasSkeletons(scene.Lines(), Places[0])));
}

TEST(PoseRetargetDebug_DrawsGoals) {
    DebugScene scene;
    REQUIRE(scene.ready);
    const struct {
        StringView name;
        bool isEnabled;
        bool isPlanted;
        Color color;
    } goals[] = {{"free", true, false, Color(0, 255, 255, 255)},
                 {"off", false, false, DisabledColor},
                 {"planted", true, true, Color(255, 0, 0, 255)}};
    double x = 100.0;
    for (const auto& goal : goals) {
        scene.AddGoal(goal.name, Vec3d(x, 0.0, 0.0), goal.isEnabled, goal.isPlanted);
        x += 100.0;
    }

    // 계산이 잘못된 목표는 그리지 않는다.
    scene.AddGoal("broken", Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0), true,
                  false);
    CHECK(scene.Lines().Size() == 2 + LinesPerGoal * 3);
    x = 100.0;
    for (const auto& goal : goals) {
        const Vec3d place(x, 0.0, 0.0);
        const Span<const BatchedLine> lines = scene.Lines();
        CHECK(HasLine(lines, place, place + Vec3d(AxisLength, 0.0, 0.0), Color::Red()));
        CHECK(HasLine(lines, place, place + Vec3d(0.0, AxisLength, 0.0), Color::Green()));
        CHECK(HasLine(lines, place, place + Vec3d(0.0, 0.0, AxisLength), Color::Blue()));
        usize edges = 0;
        for (const BatchedLine& line : lines) {
            const Vec3d offset = line.start - place;
            edges += math::Abs(math::Abs(offset.x) - HalfBox) < PlaceTolerance &&
                             math::Abs(math::Abs(offset.y) - HalfBox) < PlaceTolerance &&
                             math::Abs(math::Abs(offset.z) - HalfBox) < PlaceTolerance &&
                             line.color == goal.color
                         ? 1
                         : 0;
        }

        CHECK(edges == LinesPerGoal - 3);
        const DebugTextLabel* const label = scene.Label(goal.name);
        REQUIRE(label != nullptr);
        CHECK((IsNear(label->location, place) && label->color == goal.color));
        x += 100.0;
    }

    CHECK(scene.Label("broken") == nullptr);
}

TEST(PoseRetargetDebug_NamesChainsAndProfiles) {
    DebugScene scene({.sourceMode = RetargetSourceMode::GivenMesh, .hasDetails = true});
    REQUIRE(scene.ready);
    CHECK(scene.Label("HeroToGoblin with Crouched, Armed") != nullptr);
    const DebugTextLabel* const chain = scene.Label("reach");
    REQUIRE(chain != nullptr);
    CHECK(IsNear(chain->location, Places[0] + FollowStep::Shift));
    CHECK((chain->color == Color::White() && scene.LabelCount() == 2));
}

TEST(PoseRetargetDebug_TellsWhatWentWrong) {
    DebugScene scene;
    REQUIRE(scene.ready);
    scene.log.missingCurve = scene.N("speed_l");
    scene.log.missingGameValue = scene.N("Aim");
    scene.log.succeeds = false;
    constexpr uint32 NoGoalStep = RetargetRunInfo::NoGoalStep;
    for (const RetargetRunInfo::RestingStep& resting :
         {RetargetRunInfo::RestingStep{3, NoGoalStep, Reason::PastLod},
          RetargetRunInfo::RestingStep{4, 1, Reason::TurnedOff},
          RetargetRunInfo::RestingStep{5, NoGoalStep, Reason::IkOff}}) {
        REQUIRE(scene.log.shown.resting.TryPushBack(resting));
    }

    scene.Frame();
    CHECK(scene.Label("HeroToGoblin"
                      "\nMissing curve: speed_l"
                      "\nMissing game value: Aim"
                      "\nStep 0 gives a pose that is not finite"
                      "\nStep 3 rests: past its LOD limit"
                      "\nStep 4, goal step 1 rests: turned off by a curve or game value"
                      "\nStep 5 rests: IK is past the LOD limit of the node") != nullptr);
}

// 메시 짝 때문에 늘 쉬는 step도 까닭을 적는다.
TEST(PoseRetargetDebug_TellsWhichStepsCannotRun) {
    GivenScene scene;
    REQUIRE(scene.ready);
    scene.log.isBound = false;
    scene.Change(scene.retarget,
                 [](PoseRetargetComponent& c) noexcept { c.SetDrawsRetarget(true); });
    scene.Frame(2);
    CHECK(scene.Label("HeroToGoblin\nStep 0 rests: no chain of the target is mapped to a chain of "
                      "the source") != nullptr);
    CHECK(scene.Lines().Size() == 2);
}

// 옮기지 않는 노드는 까닭만 적고 앞의 자세를 그리지 않는다.
TEST(PoseRetargetDebug_TellsWhyTheNodeDoesNotRun) {
    DebugScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Lines().Size() == 2);
    REQUIRE(scene.RunConsole("animation.pose_retarget.enabled false"));
    scene.Frame();
    CHECK(scene.Label("HeroToGoblin\nNot running: animation.pose_retarget.enabled is off") !=
          nullptr);
    CHECK((scene.Lines().IsEmpty() && scene.LabelCount() == 1));
    REQUIRE(scene.RunConsole("animation.pose_retarget.enabled true"));
    scene.Frame();
    CHECK(HasSkeletons(scene.Lines(), Places[0]));
    scene.SetSource(scene.retarget, {});
    scene.Frame();
    CHECK(scene.Label("HeroToGoblin\nNot running: no component gives it a source mesh") != nullptr);
    CHECK(scene.Lines().IsEmpty());
}

// 그릴 때 노드를 읽으므로 World가 멈춰도 남는다.
TEST(PoseRetargetDebug_StaysWhilePaused) {
    DebugScene scene;
    REQUIRE(scene.ready);
    scene.world->Clock().SetPaused(true);
    scene.Frame(ExpiryFrames);
    CHECK(HasSkeletons(scene.Lines(), Places[0]));
    CHECK(scene.Label("HeroToGoblin") != nullptr);
}

TEST(PoseRetargetDebug_DrawsThePostProcessGraph) {
    DebugScene scene({.isPostProcess = true, .sourceMode = RetargetSourceMode::GivenMesh});
    REQUIRE(scene.ready);
    CHECK((scene.Lines().Size() == 2 && HasSkeletons(scene.Lines(), Places[0])));
    CHECK(scene.LabelCount() == 1);
}

// 사라진 메시와 컴포넌트는 바로 그리지 않는다.
TEST(PoseRetargetDebug_ForgetsWhatIsGone) {
    {
        DebugScene scene;
        REQUIRE(scene.ready);
        CHECK(!scene.DrawsNothing());
        REQUIRE(scene.world->DestroyComponent(scene.retarget));
        scene.Frame();
        CHECK(scene.DrawsNothing());
    }

    DebugScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->DestroyComponent(scene.target));
    scene.Frame();
    CHECK(scene.DrawsNothing());
    REQUIRE(scene.RunConsole("animation.pose_retarget.draw true"));
    CHECK(scene.DrawsNothing());
}

#endif

} // namespace pose_retarget_debug_tests
