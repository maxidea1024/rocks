#include "ControlRigNodeTestScene.h"

#include <AnimationRuntime/RequiredBones.h>
#include <ControlRig/RigAttributeAccess.h>
#include <Core/Math/RandomStream.h>
#include <Platform/Memory.h>
#include <Platform/Thread.h>

// 물어보는 평가, 할당, 여러 스레드다(Docs/Design/ControlRig 11.8·11.10절).
namespace control_rig_node_query_tests {

using namespace control_rig_node_test;

// 장면의 그래프를 도는 캐릭터 하나다.
struct Character {
    explicit Character(Allocator& allocator) noexcept
        : graph(allocator), pose(allocator), channels(allocator) {
    }

    bool Start(RigNodeScene& scene) noexcept {
        return graph.Initialize(scene.binding).IsOk() && pose.Reset(scene.clips.bones).IsOk();
    }

    bool Update(RigNodeScene& scene, const AnimationGraphStep& step) noexcept {
        return graph.SetParameters(scene.values.View()).IsOk() && graph.Update(step).IsOk();
    }

    bool Evaluate(RigNodeScene& scene, const AnimationGraphEvaluation& options) noexcept {
        return graph.Evaluate(scene.clips.required, pose, channels, options).IsOk();
    }

    AnimationGraphInstance graph;
    Pose pose;
    PoseChannels channels;
};

// 자세와 커브가 비트까지 같고 속성의 값이 같은지다.
bool IsSame(const Character& left, const Character& right) noexcept {
    const usize bytes = left.pose.Local().Size() * sizeof(Transform3f);
    if (left.pose.Local().Size() != right.pose.Local().Size() ||
        !platform::MemoryEquals(left.pose.Local().Data(), right.pose.Local().Data(), bytes) ||
        left.channels.curves.Size() != right.channels.curves.Size() ||
        left.channels.attributes.Size() != right.channels.attributes.Size()) {
        return false;
    }

    for (const CurveValue& curve : left.channels.curves.Values()) {
        if (!right.channels.curves.Contains(curve.name) ||
            right.channels.curves.Get(curve.name) != curve.value) {
            return false;
        }
    }

    for (const AnimationAttribute& attribute : left.channels.attributes.Values()) {
        const AnimationAttributeValue* const other = right.channels.attributes.Find(attribute.key);
        if (other == nullptr || !IsSameAnimationAttributeValue(attribute.value, *other)) {
            return false;
        }
    }

    return true;
}

// 이어지는 상태, 끊겨도 남는 상태, 앞의 결과, 컨트롤, 만들기, 커브, 속성, 자리를 모두 쓰는 rig다.
// 장면을 바꾸지 않으므로 여러 캐릭터와 스레드가 함께 쓴다.
struct BusyScene : RigNodeScene {
    BusyScene() noexcept {
        AddBones();
        AddRigCurve("Smile");
        AddRigCurve("Made");
        (void)AddControl("knob", RigControlType::Float);
        knob = N("knob");
        child = N("child");
        tip = N("tip");
        smile = N("Smile");
        made = N("Made");
        heat = N("Heat");
        follow = N("Follow");
        added = N("added");
        count = tables.Variable(N("count"), tables.Constant(RigValueType::Int, 1), true);
        log = tables.Variable(N("log"), tables.NumberArray());
        tables.Event(RigEvent::Construction);
        (void)tables.Call("Test.Action", count);
        End();
        Begin(RigEvent::Forward, Forward);
        const RigOperand kept = tables.Work(RigValueType::Float);
        (void)tables.Call("Test.KeptCount", kept, tables.Work(RigValueType::Bool));
        (void)tables.Call("Test.Append", log, kept);
        End();
        action = &Play;
        weight = Float("Weight", 1.0f);
        grip = Float("Grip", 0.0f);
        fingers = Param("Fingers", AnimationValueType::Int, Slot::FromInt(1));
        VariablePin("count", AnimationRigVariableType::Int, {fingers}, true);
        ControlPin("knob", RigControlType::Float, {grip});
    }

    static constexpr int32 Forward = 100;

    static uint32 Of(const RigHierarchy& rig, RigElementKind kind, Name name) noexcept {
        const uint32 element = rig.Find(RigElementKey{kind, name});
        CHECK(element != NoElement);
        return element;
    }

    static void Play(RigNodeScene& scene, RigExecutionContext& context, int32 step,
                     double& memory) noexcept {
        const BusyScene& self = static_cast<const BusyScene&>(scene);
        RigHierarchy& rig = context.Hierarchy();
        if (step != Forward) {
            // 만들기다. step은 손가락의 수다.
            const uint32 bone = Of(rig, RigElementKind::Bone, self.tip);
            if (!context.Builder()->AddBone(self.added, bone, Moved(0.0, 0.0, step))) {
                context.Fail(RigNodeError::OutOfMemory);
            }

            return;
        }

        memory = memory * 0.5 + context.DeltaSeconds() + context.RigToWorld().translation.x * 0.01;
        const uint32 bone = Of(rig, RigElementKind::Bone, self.child);
        Transform3d local = rig.Transform(bone, RigSpace::Local);
        const double pulled =
            rig.ControlValue(Of(rig, RigElementKind::Control, self.knob)).AsFloat();
        local.translation = local.translation + Vec3d(memory, pulled, context.WorldSeconds());
        CHECK(rig.SetTransform(bone, local, RigSpace::Local));
        const uint32 end = Of(rig, RigElementKind::Bone, self.tip);
        // 메모리가 모자라면 만들기가 더하지 못한다.
        const uint32 extra = rig.Find(RigElementKey{RigElementKind::Bone, self.added});
        if (extra != NoElement) {
            CHECK(rig.SetTransform(end, rig.Transform(extra, RigSpace::Global), RigSpace::Global));
        }

        // 메모리가 모자라면 쓰지 못한다.
        RigAttributeAccess& attributes = *context.Attributes();
        Vec3d followed;
        CHECK(attributes.Read(Child, self.follow, RigValueSlot(RigValueType::Vec3, &followed)));
        followed.z = followed.z + memory;
        (void)attributes.Write(Child, self.follow, RigValueView(RigValueType::Vec3, &followed));
        (void)attributes.Write(Tip, self.heat, RigValueView(RigValueType::Float, &memory));
        (void)attributes.WriteText(Root, self.heat,
                                   pulled > 0.0 ? "The grip pulls the hand along the rail."
                                                : "The grip pushes the hand along the rail.");
        const uint32 curve = Of(rig, RigElementKind::Curve, self.smile);
        CHECK(rig.SetCurveValue(curve, rig.CurveValue(curve) + memory));
        if (pulled > 0.0) {
            CHECK(rig.SetCurveValue(Of(rig, RigElementKind::Curve, self.made), pulled));
        }
    }

    // 다음 프레임의 값과 자리를 고른다.
    void Shuffle(RandomStream& random, AnimationGraphEvaluation& place) noexcept {
        if (random.NextUInt32Below(6) == 0) {
            const float weights[] = {0.0f, 0.4f, 1.0f, 1.0f};
            Set(weight, weights[random.NextUInt32Below(4)]);
        }

        Set(grip, random.NextFloatInRange(-1.0f, 1.0f));
        if (random.NextUInt32Below(8) == 0) {
            Set(fingers, Slot::FromInt(random.NextInt32InRange(1, 4)));
        }

        place.teleportDistance = 50.0f;
        place.componentToWorld.translation.x +=
            random.NextUInt32Below(10) == 0 ? 80.0 : random.NextDouble01();
    }

    Name knob;
    Name child;
    Name tip;
    Name smile;
    Name made;
    Name heat;
    Name follow;
    Name added;
    RigOperand count;
    RigOperand log;
    AnimationValueRef weight;
    AnimationValueRef grip;
    AnimationValueRef fingers;
};

// 묻는 평가를 아무 데나 끼워 넣어도 진짜 평가의 결과가 바뀌지 않고, 진짜 평가 앞에서 물은 답은 그
// 평가의 결과와 같다.
TEST(ControlRigNodeQuery_AsksWithoutChangingTheResult) {
    BusyScene scene;
    REQUIRE((scene.ready && scene.StartRig({}, scene.weight)));
    Character plain(scene.Memory());
    Character asked(scene.Memory());
    REQUIRE((plain.Start(scene) && asked.Start(scene)));
    RandomStream random(20261228);
    AnimationGraphEvaluation place;
    uint32 movedCount = 0;
    for (uint32 frame = 0; frame < 400; ++frame) {
        scene.Shuffle(random, place);
        const AnimationGraphStep step = scene.Step(random.NextUInt32Below(20) == 0 ? 0.6 : 0.05);
        REQUIRE((plain.Update(scene, step) && asked.Update(scene, step)));
        const auto ask = [&]() noexcept {
            AnimationGraphEvaluation query = place;
            query.isQuery = true;
            // 자리와 커브를 다르게 물어도 된다.
            if (random.NextUInt32Below(3) == 0) {
                query.componentToWorld.translation.x += random.NextDouble01() * 100.0;
            }

            query.evaluatesCurves = random.NextUInt32Below(3) != 0;
            REQUIRE(asked.Evaluate(scene, query));
        };
        for (uint32 count = random.NextUInt32Below(3); count > 0; --count) {
            ask();
        }

        // 평가하지 않고 넘어가는 프레임도 있다.
        if (random.NextUInt32Below(5) == 0) {
            continue;
        }

        AnimationGraphEvaluation query = place;
        query.isQuery = true;
        const bool isAsked = random.NextBool();
        if (isAsked) {
            REQUIRE(asked.Evaluate(scene, query));
        }

        REQUIRE(plain.Evaluate(scene, place));
        CHECK(!isAsked || IsSame(plain, asked));
        REQUIRE(asked.Evaluate(scene, place));
        CHECK(IsSame(plain, asked));
        movedCount += plain.pose.Local()[Child].translation.x != ClipX ? 1 : 0;
        // 평가한 뒤에 물으면 화면에 나간 것과 같다.
        REQUIRE(asked.Evaluate(scene, query));
        CHECK(IsSame(plain, asked));
        for (uint32 count = random.NextUInt32Below(2); count > 0; --count) {
            ask();
        }
    }

    CHECK(movedCount > 200);
}

// 첫 평가 전에 물어도 답한다. 만들기를 기다리던 rig는 여전히 기다린다.
TEST(ControlRigNodeQuery_AnswersBeforeTheFirstEvaluation) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.On(RigEvent::Construction, 1);
    scene.On(RigEvent::Forward, 2);
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32 step,
                      double&) noexcept {
        if (step == 1) {
            ++owner.calls;
        } else {
            owner.Move3(context, "tip", Vec3d(0.0, 0.0, 8.0));
        }
    };
    REQUIRE((scene.StartRig() && scene.Update(scene.Step()) && scene.Ask()));
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f) && scene.calls == 1);
    CHECK(scene.Rest() == "it has not been evaluated");
    REQUIRE(scene.Evaluate());
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f) && scene.calls == 2);
    // 평가한 뒤에는 rig를 돌리지 않고 답한다.
    REQUIRE((scene.Ask() && scene.Ask()));
    CHECK(scene.IsAt(Tip, 0.0f, 10.0f, 8.0f) && scene.calls == 2);
}

// LOD로 빠진 본을 읽는 rig도 화면과 같은 답을 한다. 화면의 평가는 그 본을 넣지 않는다.
TEST(ControlRigNodeQuery_AnswersWithTheShownBones) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    const uint32 root = scene.AddBone("root", NoElement, Moved(0.0, 0.0, 0.0));
    const uint32 child = scene.AddBone("child", root, Moved(1.0, 10.0, 0.0));
    (void)scene.AddBone("tip", child, Moved(0.0, 25.0, 0.0));
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const uint32 end = owner.Find(rig, RigElementKind::Bone, "tip");
        const double height = rig.Transform(end, RigSpace::Local).translation.y;
        owner.Move3(context, "child", Vec3d(0.0, 0.0, height));
    };
    scene.On(RigEvent::Forward);
    REQUIRE((scene.StartRig() && scene.Update(scene.Step())));
    const uint16 shown[] = {Root, Child};
    RequiredBones few(scene.Memory());
    REQUIRE(BuildBoneChains(scene.clips.bones, shown, few));
    AnimationGraphEvaluation query;
    query.shownBones = few.Evaluate();
    // 화면에 나가기 전에 물은 답, 화면의 자세, 나간 뒤에 물은 답이다.
    REQUIRE(scene.Ask(query));
    CHECK(scene.IsAt(Child, ClipX, 10.0f, 25.0f) && scene.IsAt(Tip, 0.0f, 10.0f, 0.0f));
    REQUIRE(scene.graph->Evaluate(few, scene.pose, scene.poseChannels));
    CHECK(scene.IsAt(Child, ClipX, 10.0f, 25.0f));
    REQUIRE(scene.Ask(query));
    CHECK(scene.IsAt(Child, ClipX, 10.0f, 25.0f) && scene.IsAt(Tip, 0.0f, 10.0f, 0.0f));
    // 모든 본이 나가면 클립의 자리를 읽는다.
    REQUIRE((scene.Update(scene.Step()) && scene.Ask()));
    CHECK(scene.IsAt(Child, ClipX, 10.0f, 10.0f));
}

// 쉬는 노드는 물어도 입력 그대로다.
TEST(ControlRigNodeQuery_RestingRigsPassTheInput) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        owner.Move3(context, "tip", Vec3d(0.0, 0.0, 8.0));
    };
    scene.On(RigEvent::Forward);
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    REQUIRE((scene.StartRig({}, weight) && scene.Frame()));
    scene.Set(weight, 0.0f);
    REQUIRE((scene.Update(scene.Step()) && scene.Ask()));
    CHECK(scene.IsClip());
    // 마지막 평가의 결과를 보이던 것은 그대로다.
    CHECK(scene.Rest().IsEmpty() && scene.Shown().changedBoneCount == 1);
}

// 두 번째 평가부터, 묻는 평가도 두 번째부터 할당하지 않는다.
TEST(ControlRigNodeQuery_SettledRigsDoNotAllocate) {
    BusyScene scene;
    REQUIRE((scene.ready && scene.StartRig({}, scene.weight)));
    NFailAllocator counting(scene.Memory());
    auto binding = scene.BindData(scene.data, counting);
    REQUIRE(binding);
    scene.binding = Move(binding.Value());
    Character character(counting);
    REQUIRE(character.Start(scene));
    AnimationGraphEvaluation query;
    query.isQuery = true;
    const auto frame = [&](float grip) noexcept {
        scene.Set(scene.grip, grip);
        return character.Update(scene, scene.Step(0.05)) && character.Evaluate(scene, query) &&
               character.Evaluate(scene, {}) && character.Evaluate(scene, query);
    };
    REQUIRE((frame(0.5f) && frame(0.25f)));
    // 로그 배열은 두 배씩 자란다. 자란 뒤의 몇 프레임을 본다.
    uint32 quiet = 0;
    for (uint32 round = 0; round < 40; ++round) {
        counting.DisableFailure();
        REQUIRE(frame(0.5f));
        quiet += counting.Attempts() == 0 ? 1 : 0;
    }

    CHECK(quiet > 30);
    scene.binding = {};
}

// 할당이 하나씩 실패해도 죽지 않는다. 실패한 연결은 실패로, 실패한 평가는 입력 그대로나 실패로
// 끝나고, 메모리가 돌아오면 이어서 돈다.
TEST(ControlRigNodeQuery_AllocationFailuresAreSurvived) {
    BusyScene scene;
    REQUIRE((scene.ready && scene.StartRig({}, scene.weight)));
    NFailAllocator failing(scene.Memory());
    AnimationGraphEvaluation query;
    query.isQuery = true;
    uint64 used = 0;
    const auto run = [&](uint64 attempt) noexcept {
        failing.DisableFailure();
        if (attempt > 0) {
            failing.FailOnAttempt(attempt);
        }

        auto bound = scene.BindData(scene.data, failing);
        if (!bound) {
            return bound.Error() == ErrorCode::OutOfMemory;
        }

        Character character(failing);
        if (const auto made = character.graph.Initialize(bound.Value()); !made) {
            return made.Error() == ErrorCode::OutOfMemory;
        }

        if (!character.pose.Reset(scene.clips.bones)) {
            return true;
        }

        for (uint32 frame = 0; frame < 2; ++frame) {
            // 실패는 메모리가 모자란 것뿐이다. 어느 쪽이든 다음 프레임이 이어진다.
            if (character.graph.SetParameters(scene.values.View())) {
                (void)character.graph.Update(scene.Step(0.05));
            }

            (void)character.Evaluate(scene, query);
            (void)character.Evaluate(scene, {});
        }

        used = failing.Attempts();
        failing.DisableFailure();
        return character.Update(scene, scene.Step(0.05)) && character.Evaluate(scene, {}) &&
               character.pose.Local()[Child].translation.x != ClipX;
    };
    REQUIRE(run(0));
    const uint64 attempts = used;
    CHECK(attempts > 50);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        CHECK(run(attempt));
    }
}

// 같은 자료를 쓰는 캐릭터 여럿이 함께 평가해도 혼자 돈 것과 같다.
TEST(ControlRigNodeQuery_CharactersRunInParallel) {
    constexpr uint32 ThreadCount = 4;
    constexpr uint32 FrameCount = 60;
    BusyScene scene;
    REQUIRE((scene.ready && scene.StartRig({}, scene.weight)));
    struct Worker {
        BusyScene* scene = nullptr;
        Character* character = nullptr;
        bool succeeded = true;

        static void Run(void* context) noexcept {
            Worker& worker = *static_cast<Worker*>(context);
            AnimationGraphEvaluation query;
            query.isQuery = true;
            for (uint32 frame = 1; frame <= FrameCount; ++frame) {
                AnimationGraphStep step;
                step.deltaSeconds = 0.05;
                step.worldSeconds = frame * 0.05;
                worker.succeeded = worker.succeeded &&
                                   worker.character->Update(*worker.scene, step) &&
                                   worker.character->Evaluate(*worker.scene, query) &&
                                   worker.character->Evaluate(*worker.scene, {});
            }
        }
    };
    Character alone(scene.Memory());
    REQUIRE(alone.Start(scene));
    Worker first{&scene, &alone};
    Worker::Run(&first);
    REQUIRE(first.succeeded);
    Character characters[ThreadCount] = {Character(scene.Memory()), Character(scene.Memory()),
                                         Character(scene.Memory()), Character(scene.Memory())};
    Worker workers[ThreadCount];
    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index < ThreadCount; ++index) {
        REQUIRE(characters[index].Start(scene));
        workers[index] = {&scene, &characters[index]};
    }

    for (uint32 index = 0; index < ThreadCount; ++index) {
        REQUIRE(threads[index].Start(&Worker::Run, &workers[index]) ==
                platform::ThreadStatus::Success);
    }

    for (platform::Thread& thread : threads) {
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    }

    for (uint32 index = 0; index < ThreadCount; ++index) {
        CHECK(workers[index].succeeded && IsSame(alone, characters[index]));
    }
}

} // namespace control_rig_node_query_tests
