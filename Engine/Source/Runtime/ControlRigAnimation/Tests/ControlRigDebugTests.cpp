#include "../Private/ControlRigAnimationSettings.h"
#include "../Private/ControlRigDebugRecorder.h"
#include "../Private/ControlRigDebugSubsystem.h"
#include "ControlRigNodeTestScene.h"

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <IkRigAnimation/Tests/IkRigComponentTestScene.h>

// rig의 디버그 노드가 그린 것과 그 표시다(Docs/Design/ControlRig 11.9절).
namespace control_rig_debug_tests {

using namespace control_rig_node_test;
using ik_rig_component_test::ComponentScene;
namespace mesh_fixture = ik_rig_component_test::mesh_fixture;

// --- 기록 ---

TEST(ControlRigDebug_RecordsShapesAndTexts) {
    SystemAllocator allocator;
    ControlRigDebugRecorder recorder(allocator);
    const Vec3d points[] = {Vec3d(1.0, 0.0, 0.0), Vec3d(2.0, 0.0, 0.0), Vec3d(3.0, 0.0, 0.0),
                            Vec3d(4.0, 0.0, 0.0)};
    recorder.DrawLines(points, LinearColor(1.0f, 0.0f, 0.0f, 1.0f), 2.0);
    recorder.DrawPoints(Span<const Vec3d>(points).Left(3), LinearColor(0.0f, 1.0f, 0.0f, 1.0f),
                        5.0);
    REQUIRE(recorder.Shapes().Size() == 2);
    const ControlRigDebugRecorder::Shape lines = recorder.Shapes()[0];
    const ControlRigDebugRecorder::Shape dots = recorder.Shapes()[1];
    CHECK(lines.isLines && lines.size == 2.0f && lines.color == Color::Red());
    CHECK(!dots.isLines && dots.size == 5.0f && dots.color == Color::Green());
    CHECK(recorder.PointsOf(lines).Size() == 4 && recorder.PointsOf(dots).Size() == 3);
    CHECK(recorder.PointsOf(dots)[2] == points[2]);

    // 한 노드가 같은 반복에서 다시 적으면 자리를 지키고 글만 바뀐다.
    recorder.Print(RigHierarchy::NoModule, 1, 0, "speed 1");
    recorder.Print(RigHierarchy::NoModule, 2, 0, "side");
    recorder.Print(RigHierarchy::NoModule, 1, 1, "next");
    recorder.Print(RigHierarchy::NoModule, 1, 0, "speed 22");
    REQUIRE(recorder.Texts().Size() == 3);
    CHECK(recorder.TextOf(recorder.Texts()[0]) == "speed 22");
    CHECK(recorder.TextOf(recorder.Texts()[1]) == "side");
    CHECK(recorder.TextOf(recorder.Texts()[2]) == "next");
    recorder.Clear();
    CHECK(recorder.Shapes().IsEmpty() && recorder.Texts().IsEmpty());
}

// 상한을 넘은 것과 메모리가 모자란 것은 버린다. 앞의 것은 남는다.
TEST(ControlRigDebug_RecorderHasLimits) {
    SystemAllocator allocator;
    NFailAllocator failing(allocator);
    ControlRigDebugRecorder recorder(failing);
    Array<Vec3d> many(allocator);
    REQUIRE(many.TryResize(ControlRigDebugRecorder::MaxPoints));
    recorder.DrawPoints(many.View(), LinearColor(), 1.0);
    recorder.DrawPoints(many.View().Left(1), LinearColor(), 1.0);
    CHECK(recorder.Shapes().Size() == 1);
    Array<char> text(allocator);
    REQUIRE(text.TryResize(ControlRigDebugRecorder::MaxTextBytes));
    for (char& letter : text) {
        letter = 'a';
    }

    recorder.Print(RigHierarchy::NoModule, 0, 0, StringView(text.Data(), text.Size()));
    recorder.Print(RigHierarchy::NoModule, 1, 0, "b");
    CHECK(recorder.Texts().Size() == 1);

    ControlRigDebugRecorder small(failing);
    const Vec3d line[] = {Vec3d(), Vec3d(1.0, 0.0, 0.0)};
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        failing.FailOnAttempt(attempt);
        small.DrawLines(line, LinearColor(), 1.0);
        CHECK(small.Shapes().IsEmpty());
        failing.FailOnAttempt(attempt);
        small.Print(RigHierarchy::NoModule, 0, 0, "text");
        CHECK(small.Texts().IsEmpty());
    }

    failing.DisableFailure();
    small.DrawLines(line, LinearColor(), 1.0);
    small.Print(RigHierarchy::NoModule, 0, 0, "text");
    CHECK(small.Shapes().Size() == 1 && small.PointsOf(small.Shapes()[0]).Size() == 2);
    CHECK(small.Texts().Size() == 1 && small.TextOf(small.Texts()[0]) == "text");
}

#if ROCKS_DEBUG_DRAWING

// --- World에 그리는 것 ---

constexpr AssetId RigGraphAsset{Guid{0x4352444247000000ull, 1}};
constexpr AssetId RigAsset{Guid{0x4352444247000000ull, 2}};
constexpr RigNodePin DrawPins[] = {RigExecuteInputPin(), RigInputPin("Lift", RigValueType::Float),
                                   RigExecuteOutputPin()};

// arm을 z로 Lift만큼 옮기고 root에서 arm까지의 선, 점, 글을 낸다.
void ExecuteDraw(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                 Span<const RigValueSlot>) noexcept {
    RigHierarchy& rig = context.Hierarchy();
    for (uint32 bone = 0; bone < rig.ElementCount(); ++bone) {
        if (rig.FirstParent(bone) != NoElement) {
            Transform3d local = rig.Transform(bone, RigSpace::Local);
            local.translation.z += inputs[0].Get<double>();
            CHECK(rig.SetTransform(bone, local, RigSpace::Local));
        }
    }

    if (RigDebugOutput* const debug = context.Debug()) {
        const Vec3d ends[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(10.0, 0.0, 5.0)};
        debug->DrawLines(ends, LinearColor(1.0f, 0.0f, 0.0f, 1.0f), 1.5);
        debug->DrawPoints(Span<const Vec3d>(ends + 1, 1), LinearColor(0.0f, 0.0f, 1.0f, 1.0f), 6.0);
        debug->Print(context.Module(), context.NodeIndex(), context.Iteration(), "arm raised");
    }
}

// 기준 자세에 rig 하나를 도는 메시가 있는 World다.
struct DebugScene : ComponentScene {
    DebugScene() noexcept
        : ComponentScene({.hasIkNode = false, .extraSubsystem = &ControlRigDebugSubsystem::Type}),
          rigNodes(allocator) {
        ready = ready && RegisterControlRigAnimationSettings(*settings.context) &&
                settings.context->Sync() &&
                nodes.Register(ControlRigAnimationNodeType(), ModuleLease()).IsOk() &&
                rigNodes.Register(rig_test::ExecutionNode("Test.Draw", DrawPins, &ExecuteDraw),
                                  ModuleLease());
        rigGraph = ready ? MakeRigGraph() : SharedPtr<const AnimationGraphShared>();
        rigMesh = rigGraph ? AddRigMesh() : ObjectHandle{};
        ready = ready && !rigMesh.IsNull();
    }

    ~DebugScene() {
        rigGraph.Reset();
    }

    SharedPtr<const ControlRigData> MakeRig() noexcept {
        auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
        auto program = SharedPtr<RigProgram>::TryMake(allocator, allocator);
        if (!Must(made && program)) {
            return {};
        }

        RigHierarchyBuilder builder(made.Value()->hierarchy);
        const auto root = builder.AddBone(N("root"), NoElement, Moved(0.0, 0.0, 0.0));
        RigTestTables tables(allocator);
        tables.Event(RigEvent::Forward);
        (void)tables.Call("Test.Draw", tables.Number(5.0));
        (void)tables.Emit(RigOpcode::End);
        if (!Must(root && builder.AddBone(N("arm"), root.Value(), Moved(10.0, 0.0, 0.0))) ||
            !Must(program.Value()->Link(tables.View(), rigNodes, assets.names).IsOk())) {
            return {};
        }

        made.Value()->asset = RigAsset;
        made.Value()->program = Move(program.Value());
        return SharedPtr<const ControlRigData>(Move(made.Value()));
    }

    // 출력 <- Control Rig <- 기준 자세다.
    SharedPtr<const AnimationGraphShared> MakeRigGraph() noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(allocator, allocator);
        auto asset = SharedPtr<ControlRigNodeAsset>::TryMake(allocator, MakeRig());
        if (!Must(made && asset)) {
            return {};
        }

        AnimationGraphShared& data = *made.Value();
        data.skeleton = mesh_fixture::SkeletonAsset;
        TableBuilder t(allocator);
        CHECK(
            data.nodeAssets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(asset.Value()))));
        CHECK(t.tables.references.TryPushBack(
            AnimationReference{AnimationReferenceKind::NodeAsset, NodeAssetGuid(0)}));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(ControlRigNodeKey, {2}, {t.Constant(1.0f)});
        t.Properties<AnimationControlRigProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("rig", NodeAssetGuid(0)).IsOk();
        });
        (void)t.Pose(AnimationReferencePoseNodeKey, {});
        auto program = LinkAnimationProgram(t.tables, nodes, assets.names, allocator);
        if (!Must(program.IsOk())) {
            return {};
        }

        data.program = Move(program.Value());
        return SharedPtr<const AnimationGraphShared>(Move(made.Value()));
    }

    ObjectHandle AddRigMesh() noexcept {
        const ObjectHandle added = AddMesh(AddActor());
        SoftObjectRef<AnimationGraph> reference(allocator);
        CHECK(reference.TryAssign(RigGraphAsset, {}));
        CHECK(With<SkeletalMeshComponent>(added, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationGraph(reference) &&
                   c.ApplyLoadedAnimationGraph(RigGraphAsset, rigGraph);
        }));
        return added;
    }

    bool RunConsole(StringView line) noexcept {
        config::ConfigContext& context = *settings.context;
        if (!isStartupComplete) {
            isStartupComplete = context.CompleteStartup().IsOk();
        }

        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = isStartupComplete
                                  ? context.ExecuteConsoleLine(line, {})
                                  : Result<config::ConsoleLineResult>::Failure(ErrorCode::NotReady);
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               context.Sync().IsOk();
    }

    Span<const BatchedPoint> Points() noexcept {
        (void)Lines();
        return world->GetSubsystem<LineBatchSubsystem>()->SourceBatcher().Points();
    }

    // "Control Rig <에셋>" 뒤에 rest를 붙인 글이 있으면 그 글자다.
    const DebugTextLabel* RigLabel(StringView rest) noexcept {
        StringBuilder<256> text(allocator);
        CHECK(text.TryAppendFormat("Control Rig {}{}", RigAsset, rest));
        return Label(text.View());
    }

    RigNodeRegistry rigNodes;
    SharedPtr<const AnimationGraphShared> rigGraph;
    ObjectHandle rigMesh;
    bool isStartupComplete = false;
};

TEST(ControlRigDebug_ShowsWhatTheRigDraws) {
    DebugScene scene;
    REQUIRE(scene.ready);
    scene.Frame(2);
    CHECK(ik_rig_component_test::IsNear(scene.Arm(scene.rigMesh), Vec3d(10.0, 0.0, 5.0)));
    // 켜지 않으면 기록도 하지 않는다.
    CHECK(scene.Lines().IsEmpty() && scene.Texts().Labels().IsEmpty());
    REQUIRE(scene.RunConsole("animation.control_rig.draw true"));
    CHECK(scene.Lines().IsEmpty());
    CHECK(scene.RigLabel(": 1 bones changed") != nullptr);

    const auto quarter = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>);
    REQUIRE(quarter);
    const Transform3d turned(quarter.Value(), Vec3d(100.0, 50.0, 0.0), Vec3d::One());
    REQUIRE(
        scene.With<SkeletalMeshComponent>(scene.rigMesh, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetWorldLocationAndRotation(turned.translation, turned.rotation);
        }));
    scene.Frame();
    const Span<const BatchedLine> lines = scene.Lines();
    REQUIRE(lines.Size() == 1);
    const Vec3d arm = turned.TransformPoint(Vec3d(10.0, 0.0, 5.0));
    CHECK(ik_rig_component_test::IsNear(lines[0].start, turned.translation) &&
          ik_rig_component_test::IsNear(lines[0].end, arm));
    CHECK(lines[0].color == Color::Red() && lines[0].thickness == 1.5f &&
          lines[0].depthGroup == DebugDepthGroup::Foreground);
    const Span<const BatchedPoint> points = scene.Points();
    REQUIRE(points.Size() == 1);
    CHECK(ik_rig_component_test::IsNear(points[0].position, arm));
    CHECK(points[0].color == Color::Blue() && points[0].size == 6.0f);
    const DebugTextLabel* const label = scene.RigLabel(": 1 bones changed\narm raised");
    REQUIRE(label != nullptr);
    CHECK(label->anchor == DebugTextAnchor::BottomCenter);
    CHECK(ik_rig_component_test::IsNear(label->location, Vec3d(100.0, 50.0, 25.0)));
    // rig가 없는 메시에는 글이 없다.
    CHECK(scene.Texts().Labels().Size() == 1);

    // 돌지 않으면 까닭을 적고 그린 것은 지운다.
    REQUIRE(scene.RunConsole("animation.control_rig.enabled false"));
    scene.Frame();
    CHECK(scene.Lines().IsEmpty());
    CHECK(scene.RigLabel(": input passed through, animation.control_rig.enabled is off") !=
          nullptr);
    REQUIRE(scene.RunConsole("animation.control_rig.draw false"));
    CHECK(scene.Texts().Labels().IsEmpty());
}

#endif

} // namespace control_rig_debug_tests
