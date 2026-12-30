#include "../Private/ControlRigAnimationSettings.h"
#include "ControlRigNodeTestScene.h"

#include <Base/InitializerList.h>
#include <Collision/CollisionQuery.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Platform/PlatformMath.h>

// Control Rig 노드의 갱신과 평가다(Docs/Design/ControlRig 11.8절).
namespace control_rig_node_tests {

using namespace control_rig_node_test;

// 이벤트가 돈 차례다.
struct EventLog {
    struct Run {
        int32 step = 0;
        double deltaSeconds = 0.0;
        double worldSeconds = 0.0;
        // 이 노드가 이어서 돈 수다.
        double memory = 0.0;
    };

    bool Is(uint32 index, int32 step, double deltaSeconds) const noexcept {
        return index < count && runs[index].step == step &&
               math::Abs(runs[index].deltaSeconds - deltaSeconds) < 1.0e-9;
    }

    Run runs[32];
    uint32 count = 0;
};

// 돈 것을 log에 적는 장면이다.
struct LogScene : RigNodeScene {
    LogScene() noexcept {
        AddBones();
        action = [](RigNodeScene& scene, RigExecutionContext& context, int32 step,
                    double& memory) noexcept {
            EventLog& log = static_cast<LogScene&>(scene).log;
            memory += 1.0;
            if (log.count < 32) {
                log.runs[log.count++] = {step, context.DeltaSeconds(), context.WorldSeconds(),
                                         memory};
            }
        };
    }

    // 마지막으로 돈 것이다. 없으면 0이다.
    EventLog::Run Last() const noexcept {
        return log.count > 0 ? log.runs[log.count - 1] : EventLog::Run{};
    }

    EventLog log;
};

// tip을 z로 8만큼 옮기는 rig다.
void LiftTip(RigNodeScene& scene, RigExecutionContext& context, int32, double&) noexcept {
    scene.Move3(context, "tip", Vec3d(0.0, 0.0, 8.0));
}

TEST(ControlRigNode_WeightBlendsTheResult) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.action = &LiftTip;
    scene.On(RigEvent::Forward);
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    REQUIRE(scene.StartRig({}, weight));
    REQUIRE(scene.Update(scene.Step()));
    CHECK(scene.Rest() == "it has not been evaluated");
    REQUIRE(scene.Evaluate());
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f) && scene.IsAt(Child, ClipX, 10.0f, 0.0f));
    CHECK(scene.Rest().IsEmpty() && scene.Shown().changedBoneCount == 1);

    scene.Set(weight, 0.5f);
    REQUIRE(scene.Frame());
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 4.0f) && scene.IsAt(Child, ClipX, 10.0f, 0.0f));

    scene.Set(weight, 0.0f);
    REQUIRE(scene.Frame());
    CHECK(scene.IsClip() && scene.Rest() == "its weight is 0");
    CHECK(scene.Shown().changedBoneCount == 0 && scene.BuffersAreFree());
}

// 아무것도 하지 않는 rig는 입력을 비트까지 그대로 낸다. 가중도 상관없다.
TEST(ControlRigNode_IdleRigsKeepTheInput) {
    for (const float weight : {1.0f, 0.3f}) {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        scene.AddBones();
        scene.AddRigCurve("Smile");
        scene.On(RigEvent::Forward);
        REQUIRE(scene.StartRig({}, scene.t.Constant(weight)));
        for (uint32 frame = 0; frame < 3; ++frame) {
            REQUIRE(scene.Frame());
            CHECK(scene.IsClip() && scene.poseChannels.curves.Get(scene.N("Smile")) == 0.5f);
            CHECK(scene.poseChannels.curves.Size() == 1 && scene.Shown().changedBoneCount == 0);
        }
    }
}

// rig가 본을 옮겨도 속성은 입력의 것이다. 묻기만 할 때도, 가중이 0이어도 같다.
TEST(ControlRigNode_KeepsTheInputAttributes) {
    for (const float weight : {1.0f, 0.5f, 0.0f}) {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        scene.AddBones();
        scene.action = [](RigNodeScene& moved, RigExecutionContext& context, int32,
                          double&) noexcept {
            moved.Move3(context, "child", Vec3d(8.0, 0.0, 0.0));
        };
        scene.On(RigEvent::Forward);
        REQUIRE(scene.StartRig({}, scene.t.Constant(weight)));
        for (uint32 frame = 0; frame < 3; ++frame) {
            REQUIRE(scene.Frame());
            CHECK(scene.IsAt(Child, ClipX + 8.0f * weight, 10.0f, 0.0f));
            CHECK(scene.poseChannels.attributes.Size() == 1 && scene.FollowX(Child) == ClipX);
            REQUIRE(scene.Ask());
            CHECK(scene.IsAt(Child, ClipX + 8.0f * weight, 10.0f, 0.0f));
            CHECK(scene.poseChannels.attributes.Size() == 1 && scene.FollowX(Child) == ClipX);
        }
    }
}

// 이벤트는 적은 차례로 돈다. 같은 이벤트가 다시 나오면 시간이 가지 않는다.
TEST(ControlRigNode_RunsTheEventsInOrder) {
    LogScene scene;
    REQUIRE(scene.ready);
    scene.On(RigEvent::Forward, 1);
    scene.On(RigEvent::Backward, 2);
    scene.On(RigEvent::Named, 3, scene.N("Extra"));
    scene.EventRow(AnimationRigEventType::Backward);
    scene.EventRow(AnimationRigEventType::Forward);
    scene.EventRow(AnimationRigEventType::Named, "extra");
    scene.EventRow(AnimationRigEventType::Forward);
    // rig에 없는 이벤트는 건너뛴다.
    scene.EventRow(AnimationRigEventType::Interaction);
    REQUIRE((scene.StartRig() && scene.Frame()));
    const EventLog& log = scene.log;
    CHECK(log.count == 4 && log.Is(0, 2, FrameSeconds) && log.Is(1, 1, FrameSeconds) &&
          log.Is(2, 3, FrameSeconds) && log.Is(3, 1, 0.0));
    CHECK(log.runs[0].worldSeconds == FrameSeconds);
    CHECK(scene.Rest().IsEmpty());
}

// 이벤트를 적지 않으면 Forward 하나다.
TEST(ControlRigNode_RunsForwardByDefault) {
    LogScene scene;
    REQUIRE(scene.ready);
    scene.On(RigEvent::Backward, 2);
    scene.On(RigEvent::Forward, 1);
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.log.count == 1 && scene.log.Is(0, 1, FrameSeconds));
}

// 평가하지 않은 갱신의 시간은 다음 평가가 받는다. 너무 오래 쉬었으면 끊긴 것이다(CTRD31).
TEST(ControlRigNode_SkippedFramesKeepTheirTime) {
    LogScene scene;
    REQUIRE(scene.ready);
    scene.On(RigEvent::Forward);
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.Last().memory == 1.0);
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(scene.Update(scene.Step()));
    }

    REQUIRE(scene.Evaluate());
    CHECK(scene.log.count == 2 && scene.log.Is(1, 0, 3.0 * FrameSeconds));
    CHECK(scene.Last().memory == 2.0 && scene.Last().worldSeconds == scene.worldSeconds);
    // 0.5초까지는 이어진다.
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(scene.Update(scene.Step()));
    }

    REQUIRE(scene.Evaluate());
    CHECK(scene.log.Is(2, 0, 0.5) && scene.Last().memory == 3.0);
    for (uint32 frame = 0; frame < 5; ++frame) {
        REQUIRE(scene.Update(scene.Step()));
    }

    REQUIRE(scene.Evaluate());
    CHECK(scene.log.Is(3, 0, FrameSeconds) && scene.Last().memory == 1.0);
    // 같은 갱신에서 다시 평가해도 rig는 한 번만 돈다.
    REQUIRE(scene.Evaluate());
    CHECK(scene.log.count == 4);
    REQUIRE(scene.Frame());
    CHECK(scene.log.Is(4, 0, FrameSeconds) && scene.Last().memory == 2.0);
    // 건너뛰지 않은 느린 프레임은 길어도 이어진다.
    REQUIRE(scene.Frame(0.75));
    CHECK(scene.log.Is(5, 0, 0.75) && scene.Last().memory == 3.0);
}

// 쉬었다 돌아오거나 순간 이동하면 이어지던 상태를 처음부터 한다.
TEST(ControlRigNode_InterruptionsRestartTheState) {
    LogScene scene;
    REQUIRE(scene.ready);
    scene.On(RigEvent::Forward);
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    RigNodeOptions options;
    options.maxLod = 1;
    REQUIRE(scene.StartRig(options, weight));
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.Last().memory == 2.0);
    scene.Set(weight, 0.0f);
    REQUIRE((scene.Frame() && scene.Frame()));
    CHECK(scene.log.count == 2);
    scene.Set(weight, 1.0f);
    REQUIRE(scene.Frame());
    CHECK(scene.log.count == 3 && scene.Last().memory == 1.0);
    // 쉬는 동안의 시간은 가지 않는다.
    CHECK(scene.log.Is(2, 0, FrameSeconds));

    REQUIRE(scene.Frame(FrameSeconds, 1));
    CHECK(scene.Last().memory == 2.0);
    REQUIRE(scene.Frame(FrameSeconds, 2));
    CHECK(scene.log.count == 4 && scene.IsClip());
    CHECK(scene.Rest() == "past the LOD limit of the node");
    REQUIRE(scene.Frame());
    CHECK(scene.Last().memory == 1.0);

    AnimationGraphEvaluation place;
    place.teleportDistance = 100.0f;
    const auto moveTo = [&](double x) noexcept {
        place.componentToWorld.translation = Vec3d(x, 0.0, 0.0);
        return scene.Update(scene.Step()) && scene.EvaluateWith(place);
    };
    REQUIRE(moveTo(90.0));
    CHECK(scene.Last().memory == 2.0);
    REQUIRE(moveTo(191.0));
    CHECK(scene.Last().memory == 1.0);
    // 거리를 정하지 않으면 보지 않는다.
    place.teleportDistance = 0.0f;
    REQUIRE(moveTo(5000.0));
    CHECK(scene.Last().memory == 2.0);
}

// 컨트롤 아래의 본도 받은 자리에서 시작한다. 컨트롤이 움직여도 프레임마다 같은 결과다(CTRD27).
TEST(ControlRigNode_BonesUnderControlsStayInPlace) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    const uint32 root = scene.AddBone("root", NoElement, Moved(0.0, 0.0, 0.0));
    const uint32 handle = scene.AddControl("handle", RigControlType::Position, root);
    const uint32 child = scene.AddBone("child", handle, Moved(1.0, 10.0, 0.0));
    (void)scene.AddBone("tip", child, Moved(0.0, 10.0, 0.0));
    scene.On(RigEvent::Forward);
    const AnimationValueRef place =
        scene.Param("Place", AnimationValueType::Vec3, Slot::FromFloat(5.0f, 6.0f, 7.0f));
    scene.ControlPin("handle", RigControlType::Position, {place});
    REQUIRE(scene.StartRig());
    for (uint32 frame = 0; frame < 4; ++frame) {
        REQUIRE(scene.Frame());
        CHECK(scene.IsAt(Child, ClipX, 10.0f, 0.0f) && scene.IsAt(Tip, 0.0f, 10.0f, 0.0f));
        scene.Set(place, Slot::FromFloat(static_cast<float>(frame), -3.0f, 2.0f));
    }
}

// 넣지 않은 본은 rig의 처음 자세이고, 꺼내지 않은 본은 입력 그대로다.
TEST(ControlRigNode_ChosenBonesPass) {
    const auto lift = [](RigNodeScene& scene, RigExecutionContext& context, int32,
                         double&) noexcept {
        scene.Move3(context, "child", Vec3d(0.0, 0.0, 1.0));
        scene.Move3(context, "tip", Vec3d(0.0, 0.0, 1.0));
    };
    {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        scene.AddBones();
        scene.action = lift;
        scene.On(RigEvent::Forward);
        RigNodeOptions options;
        options.inputBone = "tip";
        REQUIRE((scene.StartRig(options) && scene.Frame() && scene.Frame()));
        // 부모를 넣지 않았으므로 tip은 메시에서의 자리 (3, 20, 0)에서 시작한다.
        CHECK(scene.IsAt(Child, 1.0f, 10.0f, 1.0f) && scene.IsAt(Tip, 2.0f, 10.0f, 1.0f));
    }

    {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        scene.AddBones();
        scene.action = lift;
        scene.On(RigEvent::Forward);
        RigNodeOptions options;
        options.outputBone = "child";
        REQUIRE((scene.StartRig(options) && scene.Frame()));
        CHECK(scene.IsAt(Child, ClipX, 10.0f, 1.0f) && scene.IsAt(Tip, 0.0f, 10.0f, 0.0f));
    }

    // 자세를 넣지 않고 되돌리지도 않으면 앞의 결과에서 이어진다.
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.action = lift;
    scene.On(RigEvent::Forward);
    RigNodeOptions options;
    options.transfersPose = false;
    options.resetsToInitial = false;
    REQUIRE((scene.StartRig(options) && scene.Frame() && scene.Frame() && scene.Frame()));
    CHECK(scene.IsAt(Child, 1.0f, 10.0f, 3.0f) && scene.IsAt(Tip, 0.0f, 10.0f, 3.0f));
}

// 메시의 기준 자세를 처음 자세로 쓴다. 장면의 메시에서 child의 기준 이동은 rig와 다르다.
TEST(ControlRigNode_MeshReferencePoseReplacesTheInitial) {
    for (const bool usesMesh : {false, true}) {
        RigNodeScene scene;
        REQUIRE(scene.ready);
        scene.AddBones();
        scene.On(RigEvent::Forward);
        RigNodeOptions options;
        options.transfersPose = false;
        options.usesMeshReferencePose = usesMesh;
        REQUIRE((scene.StartRig(options) && scene.Frame()));
        const Vec3 reference = scene.clips.bones.ReferenceLocal()[Child].translation;
        const Vec3 expected = usesMesh ? reference : Vec3(1.0f, 10.0f, 0.0f);
        CHECK(reference.x != 1.0f);
        CHECK((scene.Local(Child) - expected).Length() < PlayTolerance);
    }
}

// --- 커브 ---

struct CurveScene : RigNodeScene {
    CurveScene() noexcept {
        AddBones();
        AddRigCurve("Smile");
        AddRigCurve("Made");
        On(RigEvent::Forward);
        action = [](RigNodeScene& scene, RigExecutionContext& context, int32, double&) noexcept {
            RigHierarchy& rig = context.Hierarchy();
            const uint32 smile = scene.Find(rig, RigElementKind::Curve, "Smile");
            scene.seen = Vec3d(rig.HasCurveValue(smile) ? 1.0 : 0.0, rig.CurveValue(smile), 0.0);
            if (scene.mode == Doubles) {
                CHECK(rig.SetCurveValue(smile, rig.CurveValue(smile) * 2.0));
            } else if (scene.mode == Makes) {
                CHECK(rig.SetCurveValue(scene.Find(rig, RigElementKind::Curve, "Made"), 0.8));
            } else if (scene.mode == Clears) {
                rig.ClearCurveValue(smile);
            } else if (scene.mode == Overflows) {
                CHECK(rig.SetCurveValue(smile, 1.0e300));
            }
        };
    }

    enum : int32 {
        Nothing,
        Doubles,
        Makes,
        Clears,
        Overflows
    };

    bool Plays(int32 what) noexcept {
        mode = what;
        return Frame();
    }

    // 결과의 커브의 값이다. 없으면 −1이다.
    float Curve(StringView name) noexcept {
        return poseChannels.curves.Contains(N(name)) ? poseChannels.curves.Get(N(name)) : -1.0f;
    }
};

TEST(ControlRigNode_CurvesPassThroughTheRig) {
    CurveScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    REQUIRE((scene.StartRig({}, weight) && scene.Plays(CurveScene::Doubles)));
    CHECK(scene.seen == Vec3d(1.0, 0.5, 0.0) && scene.Curve("Smile") == 1.0f);
    CHECK(scene.Curve("Made") == -1.0f);
    // 앞 프레임에 만든 커브는 이어지지 않는다.
    REQUIRE(scene.Plays(CurveScene::Makes));
    CHECK(scene.Curve("Smile") == 0.5f && scene.Curve("Made") == 0.8f);
    REQUIRE(scene.Plays(CurveScene::Clears));
    CHECK(scene.Curve("Smile") == -1.0f && scene.Curve("Made") == -1.0f);

    scene.Set(weight, 0.5f);
    REQUIRE(scene.Plays(CurveScene::Doubles));
    CHECK(scene.Curve("Smile") == 0.75f);
    REQUIRE(scene.Plays(CurveScene::Makes));
    CHECK(math::Abs(scene.Curve("Made") - 0.4f) < 1.0e-6f);
    REQUIRE(scene.Plays(CurveScene::Clears));
    CHECK(scene.Curve("Smile") == 0.25f);

    // float에 담지 못하는 값은 쓰지 않는다.
    scene.Set(weight, 1.0f);
    REQUIRE(scene.Plays(CurveScene::Overflows));
    CHECK(scene.Curve("Smile") == 0.5f);
}

TEST(ControlRigNode_CurvesCanStayOut) {
    CurveScene scene;
    REQUIRE(scene.ready);
    RigNodeOptions options;
    options.transfersCurves = false;
    REQUIRE((scene.StartRig(options) && scene.Plays(CurveScene::Nothing)));
    // rig는 커브를 받지 않았고, 정하지 않은 커브는 그대로 나간다.
    CHECK(scene.seen.x == 0.0 && scene.Curve("Smile") == 0.5f);
    REQUIRE(scene.Plays(CurveScene::Makes));
    CHECK(scene.Curve("Smile") == 0.5f && scene.Curve("Made") == 0.8f);

    // 커브를 구하지 않는 평가다.
    AnimationGraphEvaluation bare;
    bare.evaluatesCurves = false;
    scene.mode = CurveScene::Makes;
    REQUIRE((scene.Update(scene.Step()) && scene.EvaluateWith(bare)));
    CHECK(scene.poseChannels.curves.Size() == 0);
}

// --- 돌 수 없는 rig ---

TEST(ControlRigNode_UnreadableRigsPassTheInput) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddRig(false);
    scene.VariablePin("speed", AnimationRigVariableType::Float, {scene.t.Constant(1.0f)});
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.IsClip() && scene.Rest() == "the control rig cannot be run");
    REQUIRE(scene.binding->Warnings().Size() == 1);
    CHECK(StringView(scene.binding->Warnings()[0].problem) ==
          "the control rig cannot be run; the node passes its input through");
    CHECK(scene.Shown().rig == nullptr);
}

TEST(ControlRigNode_MissingBonesAreReported) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    (void)scene.AddBone("tail", NoElement, Moved(0.0, 0.0, 0.0));
    scene.action = &LiftTip;
    scene.On(RigEvent::Forward);
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f));
    REQUIRE(scene.binding->Warnings().Size() == 1);
    CHECK(scene.binding->Warnings()[0].name == scene.N("tail"));
}

// 유한하지 않은 결과의 본은 입력 그대로이고 나머지는 나간다.
TEST(ControlRigNode_ResultsThatOverflowAreDropped) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        owner.Move3(context, "child", Vec3d(0.0, 0.0, 2.0));
        owner.Move3(context, "tip", Vec3d(1.0e100, 0.0, 0.0));
    };
    scene.On(RigEvent::Forward);
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.IsAt(Child, ClipX, 10.0f, 2.0f) && scene.IsAt(Tip, 0.0f, 10.0f, 0.0f));
    // 컴포넌트의 자리를 쓸 수 없으면 돌지 않는다.
    AnimationGraphEvaluation place;
    place.componentToWorld.translation.x = platform::PlatformMath::Infinity<double>();
    REQUIRE((scene.Update(scene.Step()) && scene.EvaluateWith(place)));
    CHECK(scene.IsClip());
    CHECK(scene.Rest() == "the transform of the component cannot be used");
}

// --- 콘솔 변수 ---

struct ConsoleScene {
    ConsoleScene() noexcept {
        ready = RegisterControlRigAnimationSettings(settings.Context()) &&
                settings.Context().Sync() && settings.Context().CompleteStartup();
    }

    bool Run(StringView line) noexcept {
        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = settings.Context().ExecuteConsoleLine(line, {});
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               settings.Context().Sync().IsOk();
    }

    test::config::ConfigFixture settings{test::config::DevelopmentRules()};
    bool ready = false;
};

TEST(ControlRigNode_ConsoleVariableStopsTheRigs) {
    ConsoleScene console;
    LogScene scene;
    REQUIRE((console.ready && scene.ready));
    scene.On(RigEvent::Forward);
    REQUIRE((scene.StartRig() && scene.Frame() && scene.Frame()));
    CHECK(scene.Last().memory == 2.0);
    REQUIRE((console.Run("animation.control_rig.enabled false") && scene.Frame()));
    CHECK(scene.log.count == 2 && scene.IsClip());
    CHECK(scene.Rest() == "animation.control_rig.enabled is off");
    REQUIRE((console.Run("animation.control_rig.enabled true") && scene.Frame()));
    CHECK(scene.log.count == 3 && scene.Last().memory == 1.0);
}

// 한도를 넘은 이벤트의 결과는 쓰지 않는다. 다음 프레임에 다시 돈다.
TEST(ControlRigNode_StoppedEventsPassTheInput) {
    ConsoleScene console;
    RigNodeScene scene;
    REQUIRE((console.ready && scene.ready));
    scene.AddBones();
    scene.action = &LiftTip;
    scene.Begin(RigEvent::Forward);
    const RigOperand rounds = scene.tables.Constant(RigValueType::Int, 5000);
    const uint32 loop = scene.tables.BeginLoop(rounds);
    (void)scene.tables.Call("Test.Action", scene.tables.Constant(RigValueType::Int, 0));
    scene.tables.EndLoop(loop);
    scene.End();
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.Rest().IsEmpty() && !scene.IsClip());
    REQUIRE((console.Run("animation.control_rig.max_instructions 1000") && scene.Frame()));
    CHECK(scene.IsClip() && !scene.Rest().IsEmpty());
    REQUIRE((console.Run("animation.control_rig.max_instructions 1000000") && scene.Frame()));
    CHECK(scene.Rest().IsEmpty() && !scene.IsClip());
}

// 멈춘 만들기와 메모리가 모자란 만들기는 까닭이 다르다. 한도를 올리거나 메모리가 생기면 돌아온다.
TEST(ControlRigNode_FailedConstructionsRecover) {
    ConsoleScene console;
    RigNodeScene scene;
    REQUIRE((console.ready && scene.ready));
    scene.AddBones();
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32 step,
                      double& memory) noexcept {
        if (step == 1) {
            LiftTip(owner, context, step, memory);
        } else if (owner.mode == 1) {
            context.Fail(RigNodeError::OutOfMemory);
        } else {
            (void)context.Spend(5000);
        }
    };
    scene.On(RigEvent::Construction);
    scene.On(RigEvent::Forward, 1);
    REQUIRE((console.Run("animation.control_rig.max_instructions 1000") && scene.StartRig() &&
             scene.Frame()));
    CHECK(scene.IsClip() &&
          scene.Rest() == "the construction event stopped at the instruction limit");
    scene.mode = 1;
    REQUIRE((console.Run("animation.control_rig.max_instructions 1000000") && scene.Frame()));
    CHECK(scene.IsClip() && scene.Rest() == "there is not enough memory");
    scene.mode = 0;
    REQUIRE(scene.Frame());
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f) && scene.Rest().IsEmpty());
}

// 노드의 오류는 세기만 하고 나머지 결과는 쓴다.
TEST(ControlRigNode_NodeErrorsAreCounted) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32,
                      double& memory) noexcept {
        LiftTip(owner, context, 0, memory);
        context.Fail(RigNodeError::InvalidValue);
    };
    scene.On(RigEvent::Forward);
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f));
    CHECK(scene.Shown().failureCount == 1 && scene.Rest().IsEmpty());
}

// 만들기와 풀이가 평가에 준 상대에게 묻는다. 묻기만 하는 평가도 같다.
TEST(ControlRigNode_AsksWhomTheEvaluationGives) {
    class SilentQuery final : public CollisionQuery {
    public:
        CollisionTraceResult Trace(const CollisionTrace&,
                                   CollisionTraceHit&) const noexcept override {
            return CollisionTraceResult::Clear;
        }
    };

    struct AskScene : RigNodeScene {
        const CollisionQuery* constructed = nullptr;
        const CollisionQuery* solved = nullptr;
    };

    constexpr int32 Construct = 1;
    AskScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32 step,
                      double&) noexcept {
        auto& self = static_cast<AskScene&>(owner);
        (step == Construct ? self.constructed : self.solved) = context.Collision();
    };
    scene.On(RigEvent::Construction, Construct);
    scene.On(RigEvent::Forward);
    REQUIRE(scene.StartRig());
    const SilentQuery first;
    const SilentQuery second;
    AnimationGraphEvaluation options;
    options.collision = &first;
    REQUIRE((scene.Update(scene.Step()) && scene.EvaluateWith(options)));
    CHECK((scene.constructed == &first && scene.solved == &first));
    // 같은 입력이면 이미 구한 답을 주므로 자리를 바꿔 묻는다.
    options.collision = &second;
    options.componentToWorld.translation.x += 10.0;
    REQUIRE(scene.Ask(options));
    CHECK(scene.solved == &second);
    options.collision = nullptr;
    REQUIRE((scene.Update(scene.Step()) && scene.EvaluateWith(options)));
    CHECK(scene.solved == nullptr);
}

} // namespace control_rig_node_tests
