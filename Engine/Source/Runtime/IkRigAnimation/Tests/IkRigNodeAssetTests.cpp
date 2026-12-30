#include <Base/InitializerList.h>
#include <AnimationGraphTools/Tests/AnimationGraphAssetTestScene.h>

#include <AnimationGraph/AnimationGraphData.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigModule.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.generated.h>
#include <IkRig/SetTransformIkSolverDefinition.h>
#include <IkRigAnimation/AnimationIkGoalPins.generated.h>
#include <IkRigAnimation/AnimationIkGoalPins.h>
#include <IkRigAnimation/AnimationIkRigProperties.generated.h>
#include <IkRigAnimation/AnimationIkRigProperties.h>
#include <IkRigAnimation/IkRigAnimationModule.h>
#include <IkRigAnimation/IkRigNodeAsset.h>
#include <IkRigAnimation/IkRigNodeKeys.h>

// IK Rig 에셋을 고른 그래프를 저장하고, 컴파일하고, 읽는 시험이다(Docs/Design/IkRig 5.2·5.5절).
namespace ik_rig_node_asset_tests {

using namespace animation_graph_tools_test;

inline constexpr uint64 RigPackageId = 0x8140;

// "hand"와 "foot" 목표, 솔버 하나인 IK Rig 에셋과 노드가 등록된 그래프 장면이다.
struct RigGraphScene : GraphAssetScene {
    RigGraphScene() noexcept {
        ready = ready && RegisterIkRigTypes(env.assets.modules).IsOk() &&
                RegisterIkRigAnimationTypes(env.assets.modules).IsOk() &&
                env.nodes.Register(IkRigAnimationNodeType(), ModuleLease()).IsOk() &&
                env.documentNodes.Update().IsOk() && scene.Create<IkRig>(RigPackageId, rig) &&
                AddGoal("hand", "Hand") && AddGoal("foot", "Foot") && AddSolver();
        opener.Add(RigPackageId, rig.package);
        opener.Add(SkeletonPackageId, scene.skeleton.package);
    }

    bool AddGoal(StringView name, StringView bone) noexcept {
        IkRigGoal goal;
        goal.name = env.N(name);
        goal.bone = env.N(bone);
        return asset_test::Pointer<IkRig>(Registry(), rig.object)->goals.TryPushBack(goal).IsOk();
    }

    bool AddSolver() noexcept {
        const ObjectHandle solver = asset_test::Make<SetTransformIkSolverDefinition>(
            Registry(), GeneratedType<SetTransformIkSolverDefinition>::Id(), rig.object, "Solver");
        auto* const made = asset_test::Pointer<SetTransformIkSolverDefinition>(Registry(), solver);
        if (made == nullptr) {
            return false;
        }

        made->settings.goal = env.N("hand");
        return asset_test::WithBorrow<IkRig>(Registry(), rig.object, [&](IkRig& data) noexcept {
            return Registry().AddReference(Access(), rig.object, data.solvers, solver).IsOk();
        });
    }

    AnimationIkRigProperties Properties(std::initializer_list<StringView> goals) noexcept {
        AnimationIkRigProperties properties(env.Memory());
        properties.rig = AssetId{AssetGuid(RigPackageId)};
        for (const StringView name : goals) {
            AnimationIkGoalPins goal;
            goal.name = env.N(name);
            CHECK(properties.goals.TryPushBack(goal));
        }

        return properties;
    }

    // 기준 자세, IK 노드, 출력을 잇는다. IK 노드의 id를 준다.
    Guid AddRigNode(GraphScene& content, const AnimationIkRigProperties& properties) noexcept {
        const Guid node = content.Add(IkRigNodeKey, env.Save(properties));
        content.Connect(content.Add(AnimationReferencePoseNodeKey), "Pose", node, "Source");
        content.Connect(node, "Pose", content.Add(AnimationOutputNodeKey), "Result");
        return node;
    }

    Guid PutRigGraph(const AnimationIkRigProperties& properties) noexcept {
        GraphScene content(env);
        const Guid node = AddRigNode(content, properties);
        Put(content);
        return node;
    }

    // 배열을 맞춘 뒤의 컴파일이 node의 code 하나로만 실패하는지다.
    bool FailsOnlyWith(Code code, Guid node) noexcept {
        bool changed = false;
        CHECK(Sync(changed));
        const auto compiled = Update();
        return !compiled && diagnostics.items.Size() == 1 &&
               diagnostics.items[0].code == static_cast<uint32>(code) &&
               diagnostics.items[0].node == node && Graph().program.IsEmpty();
    }

    blend_test::SceneAsset rig;
};

TEST(IkRigNodeAsset_ReadsTheChosenRig) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    (void)scene.PutRigGraph(scene.Properties({"hand"}));
    REQUIRE(scene.Prepare());
    REQUIRE(scene.Graph().nodeAssets.Size() == 1);
    CHECK(scene.Graph().nodeAssets[0] == scene.rig.object);

    AnimationGraphData data(scene.env.Memory());
    REQUIRE(ReadAnimationGraphData(scene.Registry(), scene.Access(), scene.Graph(), data,
                                   scene.env.nodes));
    REQUIRE(data.nodeAssets.Size() == 1);
    const IkRigNodeAsset* const asset = data.nodeAssets[0]->As<IkRigNodeAsset>();
    REQUIRE(asset != nullptr && asset->Rig());
    CHECK(asset->Rig()->Goals().Size() == 2);
    CHECK(asset->Rig()->FindGoal(scene.env.N("hand")) == 0);
    CHECK(asset->Rig()->FindGoal(scene.env.N("foot")) == 1);
}

TEST(IkRigNodeAsset_NeedsARig) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    AnimationIkRigProperties properties = scene.Properties({"hand"});
    properties.rig = AssetId{};
    CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, scene.PutRigGraph(properties)));
    // 다른 타입의 에셋도 고를 수 없다.
    properties.rig = AssetId{AssetGuid(SkeletonPackageId)};
    CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, scene.PutRigGraph(properties)));
}

// rig를 고르기 전이어도 목표의 이름이 틀린 것을 알린다.
TEST(IkRigNodeAsset_GoalNamesMustBeUsable) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties,
                              scene.PutRigGraph(scene.Properties({"hand", "Hand"}))));
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties,
                              scene.PutRigGraph(scene.Properties({"hand", ""}))));
}

// 핀의 키는 목표의 이름에서 나온다. 줄의 차례를 바꿔도 연결이 따라간다.
TEST(IkRigNodeAsset_EdgesFollowTheGoalNames) {
    for (const bool isReversed : {false, true}) {
        RigGraphScene scene;
        REQUIRE(scene.ready);
        GraphScene content(scene.env);
        content.AddParameter("Hand", AnimationValueType::Vec3);
        content.AddParameter("Foot", AnimationValueType::Vec3);
        const Guid node =
            scene.AddRigNode(content, isReversed ? scene.Properties({"foot", "hand"})
                                                 : scene.Properties({"hand", "foot"}));
        for (const StringView name : {StringView("hand"), StringView("foot")}) {
            const bool isHand = name == "hand";
            const Guid value = content.Add("Animation.Parameter.Vec3",
                                           scene.env.ParameterName(isHand ? "Hand" : "Foot"));
            content.Connect(value, "Value", node, isHand ? "hand.Position" : "foot.Position");
        }

        scene.Put(content);
        REQUIRE(scene.Prepare());
        AnimationGraphData data(scene.env.Memory());
        REQUIRE(ReadAnimationGraphData(scene.Registry(), scene.Access(), scene.Graph(), data,
                                       scene.env.nodes));
        // 값 입력은 가중, 첫 목표, 둘째 목표다. 파라미터의 번호는 적은 차례다.
        const AnimationPoseNode& made = data.program->Poses()[1];
        REQUIRE(made.inputs.Size() == 3);
        CHECK(made.inputs[1].Table() == AnimationValueTable::Parameter &&
              made.inputs[2].Table() == AnimationValueTable::Parameter);
        CHECK(made.inputs[isReversed ? 2 : 1].Index() < made.inputs[isReversed ? 1 : 2].Index());
    }
}

} // namespace ik_rig_node_asset_tests
