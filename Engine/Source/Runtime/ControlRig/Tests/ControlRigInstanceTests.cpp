#include "RigInstanceTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace control_rig_instance_tests_file {

namespace {

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Control = RigElementKind::Control;
constexpr RigElementKind Curve = RigElementKind::Curve;

// step의 일이다.
enum : int32 {
    Making,
    Moving,
    Shared
};

} // namespace

// 만들기의 순서다: 처음 자세에서 시작하고, 끝나면 지금 자세를 처음 자세로 되돌린다.
TEST(ControlRigInstance_ConstructionStartsAndEndsAtTheInitialPose) {
    RigInstanceScene scene;
    const uint32 hand = scene.Bone("hand", NoElement, At(1.0, 0.0, 0.0));
    REQUIRE(scene.builder.AddCurve(scene.Text("blink")));
    // 에셋의 지금 자세는 쓰지 않는다.
    REQUIRE(scene.hierarchy.SetTransform(hand, At(9.0, 0.0, 0.0), RigSpace::Local));
    const ControlRigBone mesh[] = {{scene.Text("hand"), -1, At(3.0, 0.0, 0.0), false}};
    scene.Mesh(mesh);
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const uint32 bone = rig.Find(RigElementKey{Bone, owner.Text("hand")});
        const uint32 blink = rig.Find(RigElementKey{Curve, owner.Text("blink")});
        const double place = rig.Transform(bone, RigSpace::Local).translation.x;
        if (step == Making) {
            ++owner.calls;
            CHECK(place == 1.0 && context.DeltaSeconds() == 0.0 && context.WorldSeconds() == 7.0);
            CHECK(context.Bones() == owner.bones.Get());
            CHECK(rig.SetTransform(bone, At(5.0, 0.0, 0.0), RigSpace::Local));
            CHECK(rig.SetTransform(bone, At(2.0, 0.0, 0.0), RigSpace::Local, RigPoseKind::Initial));
            CHECK(rig.SetCurveValue(blink, 0.5));
        } else {
            CHECK(place == 2.0 && context.DeltaSeconds() == 0.25);
            CHECK(context.Bones() == owner.bones.Get() && !rig.HasCurveValue(blink));
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    scene.Start();
    CHECK(scene.rig.ConstructionSerial() == 0 && scene.calls == 0);
    CHECK(scene.Run().isComplete && scene.calls == 1);
    const uint64 serial = scene.rig.ConstructionSerial();
    CHECK(serial != 0);
    // 요청하지 않으면 다시 만들지 않는다.
    CHECK(scene.Run().isComplete && scene.calls == 1 && scene.rig.ConstructionSerial() == serial);
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.calls == 2);
    CHECK(scene.rig.ConstructionSerial() != serial);
    // rig에 없는 이벤트는 오류가 아니다.
    CHECK(!scene.rig.HasEvent(RigEvent::Backward) && scene.rig.HasEvent(RigEvent::Forward));
    CHECK(scene.Run(RigEvent::Backward).isComplete);
}

// 손댄 컨트롤만 값을 지킨다. 손대지 않은 것은 만들기가 새로 정한 처음 값이다.
TEST(ControlRigInstance_OnlyChangedControlsKeepTheirValues) {
    RigInstanceScene scene;
    for (const StringView name : {"moved", "still", "reshaped"}) {
        (void)scene.Control(name, NoElement, RigControlType::Float);
    }

    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const auto find = [&](StringView name) noexcept {
            return rig.Find(RigElementKey{Control, owner.Text(name)});
        };
        for (const StringView name : {"moved", "still"}) {
            CHECK(rig.SetControlValue(find(name), RigControlValue::FromFloat(10.0 + owner.mode),
                                      RigPoseKind::Initial));
        }

        if (owner.mode == 1) {
            // 이름은 같고 종류가 다른 컨트롤로 바꾼다.
            context.Builder()->Remove(find("reshaped"));
            RigControlSettings settings;
            settings.type = RigControlType::Position;
            CHECK(context.Builder()->AddControl(owner.Text("reshaped"), NoElement, settings));
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.Float("moved") == 10.0 && scene.Float("still") == 10.0);
    CHECK(scene.SetFloat("moved", 5.0) && scene.SetFloat("reshaped", 5.0));
    scene.mode = 1;
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.Float("moved") == 5.0 && scene.Float("still") == 11.0);
    CHECK(scene.Float("reshaped") == 0.0);
    // Reset은 지킨 값도 버린다.
    CHECK(scene.rig.Reset());
    (void)scene.Run();
    CHECK(scene.Float("moved") == 11.0);
}

// 따르는 부모를 바꾼 컨트롤은 부모도 함께 되돌린다. 값만 넣으면 다른 기준의 값이 된다.
TEST(ControlRigInstance_SwitchedParentsAreKept) {
    RigInstanceScene scene;
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const uint32 hand = scene.Bone("hand", root, At(100.0, 0.0, 0.0));
    const uint32 grip = scene.Control("grip", root, RigControlType::Position);
    REQUIRE(scene.builder.AddParent(grip, hand, RigParentWeight(0.0)));
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32) noexcept {
        if (owner.mode == 1) {
            context.Builder()->Remove(
                context.Hierarchy().Find(RigElementKey{Bone, owner.Text("hand")}));
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.Start();
    (void)scene.Run();
    const auto place = [&] noexcept {
        return scene.rig.Hierarchy().Transform(scene.Find(Control, "grip"), RigSpace::Global);
    };
    REQUIRE(
        scene.rig.Hierarchy().SwitchParent(scene.Find(Control, "grip"), scene.Find(Bone, "hand")));
    CHECK(NearTransform(place(), At(0.0, 0.0, 0.0)));
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    const RigHierarchy& rig = scene.rig.Hierarchy();
    CHECK(rig.FirstParent(scene.Find(Control, "grip")) == scene.Find(Bone, "hand"));
    CHECK(NearTransform(place(), At(0.0, 0.0, 0.0)));
    // 따르던 부모가 없어지면 처음 값이다.
    scene.mode = 1;
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(rig.FirstParent(scene.Find(Control, "grip")) == scene.Find(Bone, "root"));
    CHECK(NearTransform(rig.Transform(scene.Find(Control, "grip"), RigSpace::Local),
                        At(0.0, 0.0, 0.0)));
}

// 서로 부모를 맞바꾼 컨트롤은 되돌리는 동안에만 순환이다. 요소의 차례와 관계없이 되돌린다.
TEST(ControlRigInstance_ControlsThatTradedParentsAreKept) {
    for (const bool isUpperFirst : {true, false}) {
        RigInstanceScene scene;
        const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
        const uint32 first =
            scene.Control(isUpperFirst ? "upper" : "lower", root, RigControlType::Position);
        const uint32 second =
            scene.Control(isUpperFirst ? "lower" : "upper", root, RigControlType::Position);
        const RigParentWeight whole(1.0);
        const auto follow = [&whole](RigHierarchy& rig, uint32 child, uint32 parent) noexcept {
            return rig
                .SetParents(child, Span<const uint32>(&parent, 1),
                            Span<const RigParentWeight>(&whole, 1), RigParentChange::KeepLocal)
                .IsOk();
        };
        const uint32 upper = isUpperFirst ? first : second;
        const uint32 lower = isUpperFirst ? second : first;
        REQUIRE(follow(scene.hierarchy, lower, upper));
        scene.hierarchy.StoreAsInitial();
        scene.On(RigEvent::Construction, Making);
        scene.Start();
        (void)scene.Run();
        RigHierarchy& rig = scene.rig.Hierarchy();
        REQUIRE((follow(rig, lower, root) && follow(rig, upper, lower)));
        REQUIRE(rig.SetControlValue(upper, RigControlValue::FromVec3(Vec3d(3.0, 0.0, 0.0))));
        REQUIRE(rig.SetControlValue(lower, RigControlValue::FromVec3(Vec3d(0.0, 5.0, 0.0))));
        CHECK(scene.Run(RigEvent::Construction).isComplete);
        CHECK(rig.FirstParent(upper) == lower && rig.FirstParent(lower) == root);
        CHECK(NearTransform(rig.Transform(upper, RigSpace::Global), At(3.0, 5.0, 0.0)));
    }
}

// 만들기의 노드가 메모리를 얻지 못했으면 반쯤 만든 rig로 돌지 않고 다음에 다시 만든다.
TEST(ControlRigInstance_ConstructionRetriesWhenNodesRunOutOfMemory) {
    RigInstanceScene scene;
    (void)scene.Control("moved", NoElement, RigControlType::Float);
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        if (step == Moving) {
            CHECK(owner.mode == 0);
            return;
        }

        ++owner.calls;
        if (owner.mode == 1) {
            context.Fail(RigNodeError::OutOfMemory);
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    scene.Start();
    CHECK(scene.Run().isComplete && scene.SetFloat("moved", 5.0));
    const uint64 serial = scene.rig.ConstructionSerial();
    scene.mode = 1;
    const RigExecuteResult failed = scene.Run(RigEvent::Construction);
    CHECK(!failed.isComplete && failed.isOutOfMemory && failed.failureCount == 1);
    CHECK(!scene.Run().isComplete && scene.calls == 3);
    // 반만 만든 계층의 요소는 쓰지 못한다.
    CHECK(!scene.rig.IsConstructionStopped() && scene.rig.ConstructionSerial() == 0);
    scene.mode = 0;
    CHECK(scene.Run().isComplete && scene.calls == 4);
    CHECK(scene.Float("moved") == 5.0 && scene.rig.ConstructionSerial() > serial);
}

// 만들기를 기다리는 동안 준 값은 만들기가 더하는 컨트롤에도 들어간다.
TEST(ControlRigInstance_ValuesGivenBeforeConstructionWait) {
    RigLogCapture logs;
    logs.Find(0, "\"missing\" is not used");
    logs.Find(1, "\"typed\" is not used");
    RigInstanceScene scene;
    (void)scene.Control("typed", NoElement, RigControlType::Position);
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32) noexcept {
        RigControlSettings settings;
        settings.type = RigControlType::Float;
        CHECK(context.Builder()->AddControl(owner.Text("made"), NoElement, settings));
    };
    scene.On(RigEvent::Construction, Making);
    scene.Start();
    CHECK(scene.SetFloat("made", 1.0) && scene.SetFloat("made", 5.0));
    CHECK(scene.SetFloat("missing", 1.0) && scene.SetFloat("typed", 1.0));
    CHECK(scene.Run().isComplete && scene.Float("made") == 5.0);
    scene.rig.LogNewFailures();
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1);
    // 만든 뒤에는 바로 안다.
    CHECK(scene.SetFloat("missing", 1.0).Error() == ErrorCode::NotFound);
    CHECK(scene.SetFloat("typed", 1.0).Error() == ErrorCode::TypeMismatch);
    const double bad = 0.0 * platform::PlatformMath::Infinity<double>();
    CHECK(scene.SetFloat("made", bad).Error() == ErrorCode::InvalidArgument);
    // 지킨 값보다 새로 준 값이 이긴다.
    scene.rig.RequestConstruction();
    CHECK(scene.SetFloat("made", 6.0));
    CHECK(scene.Run().isComplete && scene.Float("made") == 6.0);
}

// 한도에 걸린 만들기는 다시 요청하거나 한도를 올릴 때까지 하지 않는다. 처음에 적은 컨트롤의 값은
// 그때까지 남는다.
TEST(ControlRigInstance_StoppedConstructionWaitsForARequest) {
    RigLogCapture logs;
    logs.Find(0, "event Construction stopped");
    RigInstanceScene scene;
    (void)scene.Control("moved", NoElement, RigControlType::Float);
    (void)scene.Control("still", NoElement, RigControlType::Float);
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        if (step == Moving) {
            CHECK(owner.mode == 0);
            return;
        }

        ++owner.calls;
        const uint32 still = context.Hierarchy().Find(RigElementKey{Control, owner.Text("still")});
        CHECK(context.Hierarchy().SetControlValue(still, RigControlValue::FromFloat(9.0)));
        if (owner.mode == 1) {
            CHECK(!context.Spend(1000000));
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    scene.Start();
    CHECK(scene.Run().isComplete && scene.SetFloat("moved", 5.0));
    REQUIRE(scene.rig.ConstructionSerial() != 0);
    scene.mode = 1;
    scene.calls = 0;
    CHECK(!scene.Run(RigEvent::Construction).isComplete);
    CHECK(!scene.Run().isComplete && !scene.Run().isComplete && scene.calls == 1);
    CHECK(scene.rig.ConstructionSerial() == 0);
    scene.rig.LogNewFailures();
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1);
    // 요청해도 고치지 않았으면 다시 멈춘다. 그래도 값은 남는다.
    scene.rig.RequestConstruction();
    CHECK(!scene.Run().isComplete && scene.calls == 2);
    CHECK(scene.rig.IsConstructionStopped());
    // 한도를 올리면 요청하지 않아도 다시 한다.
    RigExecuteInput wider = scene.Input();
    wider.maxInstructions *= 2;
    CHECK(!scene.rig.Execute(RigEvent::Forward, wider).isComplete && scene.calls == 3);
    CHECK(!scene.rig.Execute(RigEvent::Forward, wider).isComplete && scene.calls == 3);
    scene.mode = 0;
    wider.maxInstructions *= 2;
    CHECK(scene.rig.Execute(RigEvent::Forward, wider).isComplete && scene.calls == 4);
    CHECK(!scene.rig.IsConstructionStopped());
    CHECK(scene.Float("moved") == 5.0 && scene.Float("still") == 0.0);
}

// 만들기에서 난 오류도 로그에 한 번 나온다.
TEST(ControlRigInstance_FailuresAreLoggedOncePerBinding) {
    RigLogCapture logs;
    logs.Find(0, "(Test.Action) failed: the rig has no such item (item \"lost\")");
    logs.Find(1, "(Test.Action) failed: a value is not finite");
    RigInstanceScene scene;
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        if (step == Making) {
            context.Fail(RigNodeError::MissingElement, RigElementKey{Bone, owner.Text("lost")});
        } else {
            context.Fail(RigNodeError::NotFinite);
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    scene.Start();
    for (uint32 run = 0; run < 3; ++run) {
        CHECK(scene.Run().failureCount == 1);
        scene.rig.LogNewFailures();
    }

    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1);
    CHECK(scene.Run(RigEvent::Construction).failureCount == 1);
    (void)scene.Run();
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1);
    // 다시 이으면 다시 알린다.
    scene.Start();
    (void)scene.Run();
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 2 && logs.Count(1) == 2);
}

// 만들기와 정방향이 함께 부르는 이벤트의 상태는 서로 섞이지 않는다.
TEST(ControlRigInstance_ConstructionHasItsOwnState) {
    RigInstanceScene scene;
    RigTestTables& t = scene.tables;
    const Name shared = scene.Text("Shared");
    for (const RigEvent event : {RigEvent::Construction, RigEvent::Forward}) {
        t.Event(event);
        (void)t.Emit(RigOpcode::CallEvent, 2);
        (void)t.Emit(RigOpcode::End);
    }

    t.Event(RigEvent::Named, shared);
    scene.AppendCount("Test.KeptCount");
    scene.AppendCount("Test.Count");
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    (void)scene.Run();
    CHECK(scene.TakeLog(scene.rig, scene.log, 1, 1, 1, 1, 2, 2));
    (void)scene.Run(RigEvent::Construction);
    (void)scene.Run();
    CHECK(scene.TakeLog(scene.rig, scene.log, 1, 1, 1, 1));
    // 쉬었다 돌 때는 이어지는 상태만 처음부터다.
    scene.rig.InterruptState();
    (void)scene.Run();
    CHECK(scene.TakeLog(scene.rig, scene.log, 2, 1));
    scene.rig.ResetSimulation();
    (void)scene.Run();
    CHECK(scene.TakeLog(scene.rig, scene.log, 1, 1));
    (void)scene.rig.Execute(shared, scene.Input());
    CHECK(scene.TakeLog(scene.rig, scene.log, 2, 2));
}

namespace {

// 겹친 반복의 상태, 배열, 컨트롤, 부모를 모두 바꾸며 도는 rig다.
void BuildBusyRig(RigInstanceScene& scene) noexcept {
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    const uint32 hand = scene.Bone("hand", root, At(10.0, 0.0, 0.0));
    const uint32 grip = scene.Control("grip", root, RigControlType::Position);
    REQUIRE(scene.builder.AddParent(grip, hand, RigParentWeight(0.0)));
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const uint32 bone = rig.Find(RigElementKey{Bone, owner.Text("hand")});
        const uint32 control = rig.Find(RigElementKey{Control, owner.Text("grip")});
        Transform3d place = rig.Transform(bone, RigSpace::Local);
        place.translation.x += 1.5;
        CHECK(rig.SetTransform(bone, place, RigSpace::Local));
        const bool followsHand = static_cast<int32>(place.translation.x) % 2 == 0;
        CHECK(rig.SwitchParent(
            control, followsHand ? bone : rig.Find(RigElementKey{Bone, owner.Text("root")})));
    };
    RigTestTables& t = scene.tables;
    scene.Begin(RigEvent::Forward, Moving);
    const RigOperand count = t.Variable(scene.Text("count"), t.Constant(RigValueType::Int, 2));
    const uint32 outer = t.BeginLoop(count);
    const uint32 inner = t.BeginLoop(count);
    scene.AppendCount("Test.KeptCount");
    scene.AppendCount("Test.Count");
    t.EndLoop(inner);
    t.EndLoop(outer);
    scene.End();
}

// 두 인스턴스의 변수와 자세가 비트까지 같은지다.
bool RunsTheSame(ControlRigInstance& left, ControlRigInstance& right, RigOperand log) noexcept {
    const Span<const double> leftLog = left.Variable(log.Index()).Values<double>();
    const Span<const double> rightLog = right.Variable(log.Index()).Values<double>();
    bool isSame = leftLog.Size() == rightLog.Size() &&
                  left.Hierarchy().ElementCount() == right.Hierarchy().ElementCount();
    for (usize index = 0; isSame && index < leftLog.Size(); ++index) {
        isSame = leftLog[index] == rightLog[index];
    }

    for (uint32 element = 0; isSame && element < left.Hierarchy().ElementCount(); ++element) {
        for (const RigSpace space : {RigSpace::Local, RigSpace::Global}) {
            const Transform3d one = left.Hierarchy().Transform(element, space);
            const Transform3d other = right.Hierarchy().Transform(element, space);
            isSame = isSame && one.translation == other.translation &&
                     one.rotation == other.rotation && one.scale == other.scale;
        }
    }

    return isSame;
}

} // namespace

// 사본은 원본과 똑같이 이어 간다. 두 번째 사본부터 할당하지 않는다.
TEST(ControlRigInstance_CopiesContinueTheSame) {
    RigInstanceScene scene;
    BuildBusyRig(scene);
    scene.Start();
    test::NFailAllocator counting(scene.allocator);
    ControlRigInstance copy(counting);
    const auto countOf = [&](ControlRigInstance& rig) noexcept {
        return rig.Variable(rig.FindVariable(scene.Text("count"))).Get<int32>();
    };
    RandomStream random(7);
    for (uint32 round = 0; round < 40; ++round) {
        scene.rig.Variable(scene.log.Index()).Clear();
        scene.rig.Variable(scene.rig.FindVariable(scene.Text("count"))).Get<int32>() =
            random.NextInt32InRange(1, 4);
        if (random.NextUInt32Below(5) == 0) {
            scene.rig.RequestConstruction();
            CHECK(scene.rig.SetControlValue(scene.Text("grip"), RigControlType::Position,
                                            RigControlValue::FromVec3(Vec3d(round, 0.0, 0.0))));
        }

        if (random.NextUInt32Below(4) == 0) {
            scene.rig.InterruptState();
        }

        counting.DisableFailure();
        REQUIRE(copy.CopyFrom(scene.rig));
        CHECK(round < 20 || counting.Attempts() == 0);
        CHECK(copy.ConstructionSerial() == scene.rig.ConstructionSerial());
        CHECK(countOf(copy) == countOf(scene.rig));
        // 사본을 먼저 여러 번 돌려도 원본은 그대로다.
        for (uint32 run = 0; run < 1 + round % 3; ++run) {
            CHECK(copy.Execute(RigEvent::Forward, scene.Input()).isComplete);
        }

        REQUIRE(copy.CopyFrom(scene.rig));
        CHECK(copy.Execute(RigEvent::Forward, scene.Input()).isComplete);
        CHECK(scene.Run().isComplete);
        CHECK(RunsTheSame(copy, scene.rig, scene.log));
    }
}

// 할당이 어디서 실패해도 앞의 연결이나 원본은 그대로다.
TEST(ControlRigInstance_FailedAllocationsLeaveUsableRigs) {
    RigInstanceScene scene;
    BuildBusyRig(scene);
    const ControlRigBone mesh[] = {{scene.Text("root"), -1, At(1.0, 0.0, 0.0), false},
                                   {scene.Text("hand"), 0, At(2.0, 0.0, 0.0), false}};
    scene.Mesh(mesh);
    const ControlRigInstanceOptions options{true};
    uint64 attempt = 1;
    for (bool isDone = false; !isDone; ++attempt) {
        scene.counting.FailOnAttempt(attempt);
        const auto bound = scene.rig.Bind(scene.data ? scene.data : (scene.Load(), scene.data),
                                          scene.bones, options);
        isDone = bound.IsOk();
        CHECK(isDone || (bound.Error() == ErrorCode::OutOfMemory && !scene.rig.IsBound()));
    }

    CHECK(attempt > 10);
    // 만들기는 메모리가 생기면 다시 한다.
    for (attempt = 1;; ++attempt) {
        scene.counting.FailOnAttempt(attempt);
        if (scene.rig.ConstructIfRequested(scene.Input())) {
            break;
        }

        scene.counting.DisableFailure();
    }

    scene.counting.DisableFailure();
    CHECK(scene.Run().isComplete);
    CHECK(scene.rig.Hierarchy()
              .Transform(scene.Find(Bone, "hand"), RigSpace::Local, RigPoseKind::Initial)
              .translation.x == 2.0);

    // 이미 이은 것이 있으면 실패해도 그대로 돈다.
    scene.counting.FailOnAttempt(1);
    CHECK(scene.rig.Bind(scene.data, scene.bones, options).Error() == ErrorCode::OutOfMemory);
    scene.counting.DisableFailure();
    CHECK(scene.Run().isComplete);

    test::NFailAllocator failing(scene.allocator);
    ControlRigInstance expected(scene.allocator);
    REQUIRE(expected.CopyFrom(scene.rig));
    uint32 failures = 0;
    for (attempt = 1;; ++attempt) {
        ControlRigInstance copy(failing);
        failing.FailOnAttempt(attempt);
        const auto copied = copy.CopyFrom(scene.rig);
        failing.DisableFailure();
        if (copied) {
            break;
        }

        ++failures;
        CHECK(!copy.IsBound() || (!copy.Execute(RigEvent::Forward, scene.Input()).isComplete &&
                                  !copy.Execute(RigEvent::Construction, scene.Input()).isComplete));
        CHECK(copy.CopyFrom(scene.rig));
        CHECK(RunsTheSame(copy, expected, scene.log));
    }

    CHECK(failures > 10 && RunsTheSame(scene.rig, expected, scene.log));
}

// 메시의 기준 자세다. 부모가 다른 본은 component의 자리를 맞춘다.
TEST(ControlRigInstance_MeshReferencePoseFillsTheInitialPose) {
    RigInstanceScene scene;
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    // 메시에서는 twist 아래에 있다.
    const uint32 hand = scene.Bone("hand", root, At(1.0, 0.0, 0.0));
    const uint32 pivot = scene.Pivot("pivot", root, At(0.0, 5.0, 0.0));
    (void)scene.Bone("foot", pivot, At(0.0, 0.0, 0.0));
    (void)scene.Bone("extra", hand, At(0.0, 0.0, 4.0));
    const ControlRigBone mesh[] = {
        {scene.Text("root"), -1, Turned(0.0, 90.0, 0.0, 10.0), false},
        {scene.Text("twist"), 0, Turned(0.0, 0.0, 45.0, 20.0), false},
        {scene.Text("hand"), 1, At(30.0, 0.0, 0.0), false},
        {scene.Text("foot"), 0, At(0.0, 0.0, -90.0), false},
    };
    scene.Mesh(mesh);
    scene.Start({true});
    CHECK(scene.Run().isComplete);
    const RigHierarchy& rig = scene.rig.Hierarchy();
    for (const RigPoseKind pose : {RigPoseKind::Initial, RigPoseKind::Current}) {
        for (const StringView name : {"root", "hand", "foot"}) {
            const uint32 bone = scene.bones->Find(scene.Text(name));
            CHECK(NearTransform(rig.Transform(scene.Find(Bone, name), RigSpace::Global, pose),
                                scene.bones->ComponentPose()[bone]));
        }

        CHECK(NearTransform(rig.Transform(scene.Find(Bone, "extra"), RigSpace::Local, pose),
                            At(0.0, 0.0, 4.0)));
        CHECK(NearTransform(
            rig.Transform(scene.Find(RigElementKind::Pivot, "pivot"), RigSpace::Local, pose),
            At(0.0, 5.0, 0.0)));
    }

    // 고르지 않으면 에셋의 자세다.
    scene.Start();
    CHECK(scene.Run().isComplete);
    CHECK(NearTransform(scene.rig.Hierarchy().Transform(scene.Find(Bone, "hand"), RigSpace::Local),
                        At(1.0, 0.0, 0.0)));
}

namespace {

struct RigThread {
    static void Run(void* data) noexcept {
        RigThread& self = *static_cast<RigThread*>(data);
        self.start->Wait();
        for (uint32 run = 0; run < 50; ++run) {
            self.isDone =
                self.rig->Execute(RigEvent::Forward, RigInstanceScene::Input()).isComplete;
            self.rig->RequestConstruction();
        }
    }

    ControlRigInstance* rig = nullptr;
    platform::ManualResetEvent* start = nullptr;
    bool isDone = false;
};

} // namespace

// 같은 자료를 쓰는 인스턴스 여럿을 함께 만들고 돌린다.
TEST(ControlRigInstance_SharedDataRunsOnManyThreads) {
    RigInstanceScene scene;
    BuildBusyRig(scene);
    scene.Load();
    constexpr uint32 ThreadCount = 4;
    ControlRigInstance rigs[ThreadCount + 1] = {
        ControlRigInstance(scene.allocator), ControlRigInstance(scene.allocator),
        ControlRigInstance(scene.allocator), ControlRigInstance(scene.allocator),
        ControlRigInstance(scene.allocator)};
    platform::ManualResetEvent start;
    RigThread runs[ThreadCount + 1];
    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index <= ThreadCount; ++index) {
        REQUIRE(rigs[index].Bind(scene.data, scene.bones));
        runs[index].rig = &rigs[index];
        runs[index].start = &start;
        if (index < ThreadCount) {
            REQUIRE(threads[index].Start(&RigThread::Run, &runs[index]) ==
                    platform::ThreadStatus::Success);
        }
    }

    start.Signal();
    RigThread::Run(&runs[ThreadCount]);
    for (uint32 index = 0; index < ThreadCount; ++index) {
        CHECK(threads[index].Join() == platform::ThreadStatus::Success);
        CHECK(runs[index].isDone && RunsTheSame(rigs[index], rigs[ThreadCount], scene.log));
    }
}

} // namespace control_rig_instance_tests_file
