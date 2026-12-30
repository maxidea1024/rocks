#include "ControlRigNodeTestScene.h"

#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <ControlRig/RigAttributeAccess.h>

// rig가 pose의 애니메이션 속성을 읽고 쓴다(Docs/Design/ControlRig 17.7절).
namespace control_rig_node_attribute_tests {

using namespace control_rig_node_test;

using AttributeType = AnimationAttributeType;

// 클립에는 child와 tip의 이동과 값이 같은 벡터 속성 Follow가 있다(PlayScene). 할 일은 action이
// 한다.
struct AttributeScene : RigNodeScene {
    AttributeScene() noexcept : input(Memory()) {
        // 이동은 참조 pose의 것이고 속성만 는다.
        ready = ready && MoveTip(0, 0.0f);
        AddBones();
        On(RigEvent::Forward);
        follow = N("Follow");
        heat = N("Heat");
        note = N("Note");
    }

    // 가중은 weight로 바꾼다. 입력의 속성을 input에 적어 둔다.
    bool StartHeated() noexcept {
        weight = Float("Weight", 0.0f);
        return ready && StartRig({}, weight) && Frame() && input.TryAssign(Attributes()).IsOk() &&
               input.Size() == 2 && (Set(weight, 1.0f), true);
    }

    const AnimationAttributeSet& Attributes() const noexcept {
        return poseChannels.attributes;
    }

    const AnimationAttributeValue* Get(uint16 bone, Name name, AttributeType type) const noexcept {
        return Attributes().Find({bone, name, type});
    }

    bool IsInput() const noexcept {
        return IsSameSet(Attributes(), input);
    }

    static bool IsSameSet(const AnimationAttributeSet& left,
                          const AnimationAttributeSet& right) noexcept {
        bool isSame = left.Size() == right.Size();
        for (uint32 index = 0; isSame && index < left.Size(); ++index) {
            const AnimationAttribute& first = left.Values()[index];
            const AnimationAttribute& second = right.Values()[index];
            isSame = first.key == second.key && first.mode == second.mode &&
                     IsSameAnimationAttributeValue(first.value, second.value);
        }

        return isSame;
    }

    // rig의 노드가 쓰는 것처럼 쓴다.
    template <typename T>
    static bool Write(RigExecutionContext& context, uint32 bone, Name name, RigValueType type,
                      const T& value) noexcept {
        return context.Attributes()->Write(bone, name, RigValueView(type, &value)).IsOk();
    }

    static bool WriteHeat(AttributeScene& scene, RigExecutionContext& context, uint32 bone,
                          double value) noexcept {
        return Write(context, bone, scene.heat, RigValueType::Float, value);
    }

    // child의 Follow를 바꾸고 root에 Heat를 만든다.
    static void HeatAndFollow(RigNodeScene& owner, RigExecutionContext& context, int32,
                              double&) noexcept {
        AttributeScene& scene = static_cast<AttributeScene&>(owner);
        CHECK(WriteHeat(scene, context, Root, 8.0));
        CHECK(Write(context, Child, scene.follow, RigValueType::Vec3, Vec3d(1.0, 2.0, 3.0)));
    }

    AnimationAttributeSet input;
    AnimationValueRef weight;
    Name follow;
    Name heat;
    Name note;
};

TEST(ControlRigNodeAttributes_ReadAndWriteEveryType) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        AttributeScene& self = static_cast<AttributeScene&>(owner);
        RigAttributeAccess* const attributes = context.Attributes();
        REQUIRE(attributes != nullptr);
        // 입력을 읽는다. 타입이나 이름이 다르면 없다.
        Vec3d place;
        double number = 5.0;
        CHECK(attributes->Read(Child, self.follow, RigValueSlot(RigValueType::Vec3, &place)));
        CHECK(place == Vec3d(ClipX, 10.0, 0.0));
        CHECK(!attributes->Read(Child, self.follow, RigValueSlot(RigValueType::Float, &number)) &&
              !attributes->Read(Child, self.heat, RigValueSlot(RigValueType::Float, &number)) &&
              !attributes->Read(Root, self.follow, RigValueSlot(RigValueType::Vec3, &place)));
        CHECK(number == 5.0);

        const Quatd turn(0.0, 0.0, 1.0, 0.0);
        const Transform3d grip(turn, Vec3d(1.0, 2.0, 3.0), Vec3d(2.0, 2.0, 2.0));
        CHECK(self.Write(context, Child, self.heat, RigValueType::Float, 1.5) &&
              self.Write(context, Child, self.heat, RigValueType::Int, int32{-7}) &&
              self.Write(context, Child, self.heat, RigValueType::Vec3, Vec3d(4.0, 5.0, 6.0)) &&
              self.Write(context, Child, self.heat, RigValueType::Quaternion, turn) &&
              self.Write(context, Child, self.heat, RigValueType::Transform, grip));
        CHECK(attributes->WriteText(Child, self.heat, "hot"));

        // 쓴 것이 바로 읽힌다.
        int32 whole = 0;
        Quatd rotation;
        Transform3d transform;
        StringView text;
        CHECK(attributes->Read(Child, self.heat, RigValueSlot(RigValueType::Float, &number)) &&
              number == 1.5);
        CHECK(attributes->Read(Child, self.heat, RigValueSlot(RigValueType::Int, &whole)) &&
              whole == -7);
        CHECK(attributes->Read(Child, self.heat, RigValueSlot(RigValueType::Vec3, &place)) &&
              place == Vec3d(4.0, 5.0, 6.0));
        CHECK(
            attributes->Read(Child, self.heat, RigValueSlot(RigValueType::Quaternion, &rotation)) &&
            rotation == turn);
        CHECK(
            attributes->Read(Child, self.heat, RigValueSlot(RigValueType::Transform, &transform)) &&
            NearTransform(transform, grip));
        CHECK(attributes->ReadText(Child, self.heat, text) && text == "hot");
        ++owner.calls;
    };
    REQUIRE(scene.Frame());
    CHECK(scene.calls == 1 && scene.Attributes().Size() == scene.input.Size() + 6);
    const AnimationAttributeValue* const whole = scene.Get(Child, scene.heat, AttributeType::Int);
    CHECK(whole != nullptr && whole->Get<int32>() == -7);
    const AnimationAttributeValue* const grip =
        scene.Get(Child, scene.heat, AttributeType::Transform);
    CHECK(grip != nullptr && grip->Get<Transform3f>().scale == Vec3(2.0f, 2.0f, 2.0f));
    const AnimationAttributeValue* const text = scene.Get(Child, scene.heat, AttributeType::Text);
    CHECK(text != nullptr && text->Get<AnimationAttributeText>()->View() == "hot");
}

// 쓴 속성은 rig의 가중만큼 입력과 섞이고 쓰지 않은 속성은 그대로다. 다음 프레임에는 남지 않는다.
TEST(ControlRigNodeAttributes_BlendByTheWeight) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    for (const float weight : {1.0f, 0.75f, 0.3f}) {
        scene.action = &AttributeScene::HeatAndFollow;
        scene.Set(scene.weight, weight);
        REQUIRE(scene.Frame());
        AnimationAttributeSet written(scene.Memory());
        AnimationAttributeSet expected(scene.Memory());
        REQUIRE((written.TryAssign(scene.input) && expected.TryAssign(scene.input)));
        REQUIRE((written.TrySet(Root, scene.heat, 8.0f) &&
                 written.TrySet(Child, scene.follow, Vec3(1.0f, 2.0f, 3.0f))));
        REQUIRE(BlendAnimationAttributes(expected, written, weight));
        // 쓰지 않은 것은 섞으면서 생기는 오차도 없다.
        const AnimationAttributeKey kept{Tip, scene.follow, AttributeType::Vector};
        REQUIRE(expected.TrySet(Tip, scene.follow, *scene.input.Find(kept)));
        CHECK(AttributeScene::IsSameSet(scene.Attributes(), expected));

        scene.action = [](RigNodeScene&, RigExecutionContext&, int32, double&) noexcept {};
        REQUIRE(scene.Frame());
        CHECK(scene.IsInput());
    }
}

// 입력에 없던 속성은 타입마다 기본값에서 섞는다.
TEST(ControlRigNodeAttributes_EveryTypeBlends) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        AttributeScene& self = static_cast<AttributeScene&>(owner);
        const Quatd turn = Quatd(0.0, 0.0, 0.6, 0.8);
        const Transform3d grip(turn, Vec3d(4.0, 8.0, 12.0), Vec3d(3.0, 3.0, 3.0));
        CHECK(self.Write(context, Root, self.heat, RigValueType::Int, int32{10}) &&
              self.Write(context, Root, self.heat, RigValueType::Quaternion, turn) &&
              self.Write(context, Root, self.heat, RigValueType::Transform, grip));
        CHECK(context.Attributes()->WriteText(Root, self.heat, "hot"));
    };
    AnimationAttributeSet written(scene.Memory());
    REQUIRE(scene.Frame());
    REQUIRE(written.TryAssign(scene.Attributes()));
    for (const float weight : {0.75f, 0.3f}) {
        scene.Set(scene.weight, weight);
        REQUIRE(scene.Frame());
        AnimationAttributeSet expected(scene.Memory());
        REQUIRE(expected.TryAssign(scene.input));
        REQUIRE(BlendAnimationAttributes(expected, written, weight));
        for (const AttributeType type : {AttributeType::Int, AttributeType::Quaternion,
                                         AttributeType::Transform, AttributeType::Text}) {
            const AnimationAttributeValue* const found = scene.Get(Root, scene.heat, type);
            const AnimationAttributeValue* const wanted = expected.Find({Root, scene.heat, type});
            REQUIRE((found != nullptr && wanted != nullptr));
            CHECK(IsSameAnimationAttributeValue(*found, *wanted));
        }
    }
}

// 만들기가 쓴 것은 만든 프레임에만 있다.
TEST(ControlRigNodeAttributes_ConstructionWritesOnce) {
    AttributeScene scene;
    REQUIRE(scene.ready);
    scene.On(RigEvent::Construction, 1);
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32 step,
                      double&) noexcept {
        AttributeScene& self = static_cast<AttributeScene&>(owner);
        CHECK(step != 1 || self.WriteHeat(self, context, Root, 8.0));
    };
    REQUIRE((scene.StartRig() && scene.Frame()));
    const AnimationAttributeValue* const heat = scene.Get(Root, scene.heat, AttributeType::Float);
    CHECK(heat != nullptr && heat->Get<float>() == 8.0f);
    REQUIRE(scene.Frame());
    CHECK(scene.Get(Root, scene.heat, AttributeType::Float) == nullptr);
}

// 메모리가 모자란 평가가 성공했다면 입력 그대로이거나 다 쓴 것이다.
TEST(ControlRigNodeAttributes_AllocationFailuresKeepWholeResults) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        AttributeScene& self = static_cast<AttributeScene&>(owner);
        (void)self.WriteHeat(self, context, Root, 8.0);
    };
    NFailAllocator failing(scene.Memory());
    uint64 used = 0;
    uint32 restedCount = 0;
    // 그래프를 만든 뒤의 첫 평가에서 attempt번째 할당이 실패한다. 0이면 실패하지 않는다.
    const auto run = [&](uint64 attempt) noexcept {
        failing.DisableFailure();
        auto bound = scene.BindData(scene.data, failing);
        AnimationGraphInstance graph(failing);
        Pose pose(failing);
        PoseChannels channels(failing);
        REQUIRE((bound && graph.Initialize(bound.Value()) && pose.Reset(scene.clips.bones) &&
                 graph.SetParameters(scene.values.View()) && graph.Update(scene.Step())));
        failing.DisableFailure();
        if (attempt > 0) {
            failing.FailOnAttempt(attempt);
        }

        const bool isDone = graph.Evaluate(scene.clips.required, pose, channels).IsOk();
        used = failing.Attempts();
        failing.DisableFailure();
        if (!isDone) {
            CHECK(attempt > 0);
            return;
        }

        const AnimationAttributeValue* const heat =
            channels.attributes.Find({Root, scene.heat, AttributeType::Float});
        if (heat == nullptr) {
            CHECK(attempt > 0 && AttributeScene::IsSameSet(channels.attributes, scene.input));
            ++restedCount;
            return;
        }

        CHECK(channels.attributes.Size() == scene.input.Size() + 1 && heat->Get<float>() == 8.0f);
    };
    run(0);
    const uint64 attempts = used;
    CHECK(attempts > 5);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        run(attempt);
    }

    CHECK(restedCount > 0);
}

// 프로젝트가 정한 방식으로 섞는다.
TEST(ControlRigNodeAttributes_UseTheProjectModes) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    scene.action = &AttributeScene::HeatAndFollow;
    AnimationAttributeBlendModeTable modes(scene.Memory());
    REQUIRE(modes.TrySet(scene.follow, AnimationAttributeBlendMode::Override));
    AnimationGraphEvaluation options;
    options.attributeModes = &modes;
    for (const float weight : {0.4f, 0.6f}) {
        scene.Set(scene.weight, weight);
        REQUIRE((scene.Update(scene.Step()) && scene.EvaluateWith(options)));
        const AnimationAttributeValue* const follow =
            scene.Get(Child, scene.follow, AttributeType::Vector);
        REQUIRE(follow != nullptr);
        // 가중이 큰 쪽의 값이다.
        CHECK(follow->Get<Vec3>() ==
              (weight > 0.5f ? Vec3(1.0f, 2.0f, 3.0f) : Vec3(ClipX, 10.0f, 0.0f)));
        const AnimationAttributeValue* const heat =
            scene.Get(Root, scene.heat, AttributeType::Float);
        REQUIRE(heat != nullptr);
        CHECK(Near(heat->Get<float>(), 8.0f * weight, 1.0e-5f));
        for (const AnimationAttribute& each : scene.Attributes().Values()) {
            CHECK(each.mode == modes.ModeOf(each.key.name));
        }
    }
}

// 앞의 이벤트가 쓴 것을 뒤의 이벤트가 읽는다. 하나라도 멈추면 모두 버린다.
TEST(ControlRigNodeAttributes_EventsShareAndStoppedOnesAreDropped) {
    AttributeScene scene;
    REQUIRE(scene.ready);
    scene.On(RigEvent::Backward, 1);
    scene.EventRow(AnimationRigEventType::Backward);
    scene.EventRow(AnimationRigEventType::Forward);
    REQUIRE(scene.StartHeated());
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32 step,
                      double&) noexcept {
        AttributeScene& self = static_cast<AttributeScene&>(owner);
        double heat = 0.0;
        const bool isFound =
            context.Attributes()->Read(Root, self.heat, RigValueSlot(RigValueType::Float, &heat));
        CHECK(isFound == (step == 0));
        CHECK(self.WriteHeat(self, context, Root, heat + 2.0));
        if (step == 0 && owner.mode == 1) {
            (void)context.Spend(NumericLimits<uint64>::Max() / 2);
        }
    };
    REQUIRE(scene.Frame());
    const AnimationAttributeValue* const heat = scene.Get(Root, scene.heat, AttributeType::Float);
    CHECK(heat != nullptr && heat->Get<float>() == 4.0f);
    scene.mode = 1;
    REQUIRE(scene.Frame());
    CHECK(scene.Rest() == "an event stopped at the instruction limit" && scene.IsInput());
    // 멈춘 실행이 쓴 것은 다음 실행에도 없다.
    scene.mode = 0;
    REQUIRE(scene.Frame());
    CHECK(scene.Attributes().Size() == scene.input.Size() + 1);
}

// LOD로 빠진 본에 쓴 것은 그 실행에서만 보인다.
TEST(ControlRigNodeAttributes_SkippedBonesAreLeftOut) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        AttributeScene& self = static_cast<AttributeScene&>(owner);
        double heat = 0.0;
        CHECK((self.WriteHeat(self, context, Child, 3.0) &&
               self.WriteHeat(self, context, Tip, 5.0) &&
               self.Write(context, Tip, self.follow, RigValueType::Vec3, Vec3d(9.0, 9.0, 9.0))));
        CHECK(
            context.Attributes()->Read(Tip, self.heat, RigValueSlot(RigValueType::Float, &heat)) &&
            heat == 5.0);
    };
    const uint16 shown[] = {Root, Child};
    RequiredBones few(scene.Memory());
    REQUIRE(BuildBoneChains(scene.clips.bones, shown, few));
    AnimationGraphEvaluation query;
    query.shownBones = few.Evaluate();
    // 화면에 나가기 전과 나간 뒤에 물은 답에서 빠진 본은 입력 그대로다.
    const auto isAsked = [&]() noexcept {
        if (!scene.Ask(query)) {
            return false;
        }

        const AnimationAttributeValue* const tip =
            scene.Get(Tip, scene.follow, AttributeType::Vector);
        return scene.Attributes().Size() == scene.input.Size() + 1 &&
               scene.Get(Child, scene.heat, AttributeType::Float) != nullptr && tip != nullptr &&
               tip->Get<Vec3>() == Vec3(0.0f, 10.0f, 0.0f);
    };
    REQUIRE(scene.Update(scene.Step()));
    CHECK(isAsked());
    REQUIRE(scene.graph->Evaluate(few, scene.pose, scene.poseChannels));
    // child의 Follow와 Heat다.
    CHECK(scene.Attributes().Size() == 2 &&
          scene.Get(Tip, scene.heat, AttributeType::Float) == nullptr);
    CHECK(isAsked());
}

// 같은 글을 프레임마다 쓰면 할당하지 않고, 바뀐 글은 바로 보인다.
TEST(ControlRigNodeAttributes_TheSameTextIsSharedOverFrames) {
    AttributeScene scene;
    REQUIRE(scene.StartHeated());
    scene.action = [](RigNodeScene& owner, RigExecutionContext& context, int32, double&) noexcept {
        const StringView texts[] = {"The first text that does not fit inside a string object.",
                                    "The second text that does not fit inside a string object."};
        CHECK(context.Attributes()->WriteText(Root, static_cast<AttributeScene&>(owner).note,
                                              texts[owner.mode]));
    };
    const auto shown = [&]() noexcept -> const String* {
        const AnimationAttributeValue* const note =
            scene.Get(Root, scene.note, AttributeType::Text);
        return note != nullptr ? note->Get<AnimationAttributeText>().Get() : nullptr;
    };
    for (const float weight : {1.0f, 0.25f}) {
        scene.mode = 0;
        scene.Set(scene.weight, weight);
        REQUIRE(scene.Frame());
        const String* const first = shown();
        REQUIRE((first != nullptr && first->View().StartsWith("The first")));
        REQUIRE((scene.Frame() && scene.Frame()));
        CHECK(shown() == first);
        scene.mode = 1;
        REQUIRE(scene.Frame());
        CHECK(shown() != nullptr && shown()->View().StartsWith("The second"));
    }
}

// 엔진의 노드가 그래프의 pose까지 닿는다.
TEST(ControlRigNodeAttributes_EngineNodesReachThePose) {
    RigNodeScene scene;
    REQUIRE(scene.ready);
    scene.AddBones();
    for (const StringView key : {"Rig.GetAnimationAttribute", "Rig.SetAnimationAttribute"}) {
        const RegisteredRigNode* const node = EngineRigNodes().Find(key);
        REQUIRE(node != nullptr);
        REQUIRE(scene.rigNodes.Register(node->type, ModuleLease()));
    }

    // 두 번째 노드는 첫 번째 노드가 쓴 것을 읽어 child에 쓴다.
    RigTestTables& tables = scene.tables;
    const RigOperand heat = tables.NameConstant(scene.N("Heat"));
    const RigOperand read = tables.Work(RigValueType::Float);
    tables.Event(RigEvent::Forward);
    (void)tables.Call("Rig.SetAnimationAttribute", heat, tables.NameConstant(Name()),
                      tables.Number(6.0), tables.Work(RigValueType::Bool));
    (void)tables.Call("Rig.GetAnimationAttribute", heat, tables.NameConstant(scene.N("root")),
                      tables.Number(1.0), read, tables.Work(RigValueType::Bool));
    (void)tables.Call("Rig.SetAnimationAttribute", heat, tables.NameConstant(scene.N("child")),
                      read, tables.Work(RigValueType::Bool));
    scene.End();
    REQUIRE((scene.StartRig() && scene.Frame()));
    CHECK(scene.Rest().IsEmpty() && scene.Shown().failureCount == 0);
    for (const uint16 bone : {Root, Child}) {
        const AnimationAttributeValue* const found =
            scene.poseChannels.attributes.Find({bone, scene.N("Heat"), AttributeType::Float});
        CHECK(found != nullptr && found->Get<float>() == 6.0f);
    }
}

} // namespace control_rig_node_attribute_tests
