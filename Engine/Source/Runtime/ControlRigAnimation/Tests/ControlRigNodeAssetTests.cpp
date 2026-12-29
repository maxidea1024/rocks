#include <Base/InitializerList.h>
#include <AnimationGraphTools/Tests/AnimationGraphAssetTestScene.h>

#include <AnimationGraph/AnimationGraphData.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRig/ControlRig.h>
#include <ControlRig/ControlRigModule.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/Tests/RigTestProgram.h>
#include <ControlRigAnimation/AnimationControlRigProperties.generated.h>
#include <ControlRigAnimation/AnimationControlRigProperties.h>
#include <ControlRigAnimation/ControlRigAnimationModule.h>
#include <ControlRigAnimation/ControlRigNodeAsset.h>
#include <ControlRigAnimation/ControlRigNodeKeys.h>
#include <Core/Text/StringView.h>
#include <TestSupport/NFailAllocator.h>

// Control Rig 에셋을 고른 그래프를 저장하고, 컴파일하고, 읽는 시험이다(Docs/Design/ControlRig
// 11.7·11.10절).
namespace control_rig_node_asset_tests {

using namespace animation_graph_tools_test;

inline constexpr uint64 RigPackageId = 0x8150;

// 본이 둘이고 Forward에 아무것도 하지 않는 rig 에셋과 노드가 등록된 그래프 장면이다.
struct RigGraphScene : GraphAssetScene {
    explicit RigGraphScene(bool isCompiled = true) noexcept {
        ready = ready && RegisterControlRigTypes(env.assets.modules).IsOk() &&
                RegisterControlRigAnimationTypes(env.assets.modules).IsOk() &&
                env.nodes.Register(ControlRigAnimationNodeType(), ModuleLease()).IsOk() &&
                env.documentNodes.Update().IsOk() && scene.Create<ControlRig>(RigPackageId, rig) &&
                AddBone("Hand", true) && AddBone("Added", false) && (!isCompiled || AddProgram());
        opener.Add(RigPackageId, rig.package);
        opener.Add(SkeletonPackageId, scene.skeleton.package);
    }

    ControlRig& Rig() noexcept {
        return *asset_test::Pointer<ControlRig>(Registry(), rig.object);
    }

    bool AddBone(StringView name, bool isFromSkeleton) noexcept {
        ControlRigElement bone(env.Memory());
        bone.kind = RigElementKind::Bone;
        bone.name = env.N(name);
        bone.isFromSkeleton = isFromSkeleton;
        return Rig().elements.TryPushBack(Move(bone)).IsOk();
    }

    bool AddProgram() noexcept {
        rig_test::RigTestTables tables(env.Memory());
        (void)tables.Variable(env.N("speed"), tables.Number(1.0), true);
        tables.Event(RigEvent::Forward);
        (void)tables.Emit(RigOpcode::End);
        return WriteRigProgram(tables.View(), *Registry().Names(), Rig().program).IsOk();
    }

    AnimationControlRigProperties Properties(std::initializer_list<StringView> variables) noexcept {
        AnimationControlRigProperties properties(env.Memory());
        properties.rig = AssetId{AssetGuid(RigPackageId)};
        for (const StringView name : variables) {
            AnimationRigVariablePin pin;
            pin.name = env.N(name);
            CHECK(properties.variables.TryPushBack(pin));
        }

        return properties;
    }

    // input, Control Rig 노드, 출력을 잇는다. Control Rig 노드의 id를 준다.
    Guid AddRigNode(GraphScene& content, const AnimationControlRigProperties& properties) noexcept {
        const Guid node = content.Add(ControlRigNodeKey, env.Save(properties));
        content.Connect(content.Add(AnimationReferencePoseNodeKey), "Pose", node, "Source");
        content.Connect(node, "Pose", content.Add(AnimationOutputNodeKey), "Result");
        return node;
    }

    Guid PutRigGraph(const AnimationControlRigProperties& properties) noexcept {
        GraphScene content(env);
        const Guid node = AddRigNode(content, properties);
        Put(content);
        return node;
    }

    ErrorCode Read(AnimationGraphData& data) noexcept {
        const auto read = ReadAnimationGraphData(Registry(), Access(), Graph(), data, env.nodes);
        return read ? ErrorCode::None : read.Error();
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

TEST(ControlRigNodeAsset_ReadsTheChosenRig) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    (void)scene.PutRigGraph(scene.Properties({"speed"}));
    REQUIRE(scene.Prepare());
    REQUIRE(scene.Graph().nodeAssets.Size() == 1);
    CHECK(scene.Graph().nodeAssets[0] == scene.rig.object);
    AnimationGraphData data(scene.env.Memory());
    REQUIRE(scene.Read(data) == ErrorCode::None);
    REQUIRE(data.nodeAssets.Size() == 1);
    const ControlRigNodeAsset* const asset = data.nodeAssets[0]->As<ControlRigNodeAsset>();
    REQUIRE(asset != nullptr && asset->Rig());
    const ControlRigData& rig = *asset->Rig();
    CHECK(rig.hierarchy.ElementCount() == 2 && rig.skeletonBones.Size() == 1);
    CHECK(rig.program->FindVariable(scene.env.N("speed")) != RigProgram::NoIndex);
    CHECK(rig.asset.value == AssetGuid(RigPackageId));
}

// 컴파일하지 않았거나 깨진 rig는 그래프를 막지 않는다. 노드가 쉰다.
TEST(ControlRigNodeAsset_UnreadableRigsAreEmpty) {
    for (const bool isBroken : {false, true}) {
        RigGraphScene scene(isBroken);
        REQUIRE(scene.ready);
        if (isBroken) {
            REQUIRE(scene.Rig().program.TryResize(scene.Rig().program.Size() / 2));
        }

        (void)scene.PutRigGraph(scene.Properties({}));
        REQUIRE(scene.Prepare());
        AnimationGraphData data(scene.env.Memory());
        REQUIRE(scene.Read(data) == ErrorCode::None);
        const ControlRigNodeAsset* const asset = data.nodeAssets[0]->As<ControlRigNodeAsset>();
        CHECK(asset != nullptr && !asset->Rig());
    }
}

TEST(ControlRigNodeAsset_AllocationFailuresAreReported) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    test::NFailAllocator failing(scene.env.Memory());
    REQUIRE(ReadControlRigNodeAsset(scene.Registry(), scene.Access(), scene.rig.object, failing));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto read =
            ReadControlRigNodeAsset(scene.Registry(), scene.Access(), scene.rig.object, failing);
        CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
    }
}

TEST(ControlRigNodeAsset_NeedsARig) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    AnimationControlRigProperties properties = scene.Properties({});
    properties.rig = AssetId{};
    CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, scene.PutRigGraph(properties)));
    // 다른 타입의 에셋도 고를 수 없다.
    properties.rig = AssetId{AssetGuid(SkeletonPackageId)};
    CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, scene.PutRigGraph(properties)));
}

TEST(ControlRigNodeAsset_PinNamesMustBeUsable) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties,
                              scene.PutRigGraph(scene.Properties({"speed", "Speed"}))));
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties,
                              scene.PutRigGraph(scene.Properties({"speed", ""}))));
}

// 가산 자세에는 rig를 쓸 수 없다.
TEST(ControlRigNodeAsset_AdditivePosesAreRejected) {
    RigGraphScene scene;
    REQUIRE(scene.ready);
    GraphScene content(scene.env);
    const Guid node = content.Add(ControlRigNodeKey, scene.env.Save(scene.Properties({})));
    content.Connect(content.Add(AnimationAdditiveIdentityNodeKey), "Pose", node, "Source");
    content.Connect(node, "Pose", content.Add(AnimationOutputNodeKey), "Result");
    scene.Put(content);
    CHECK(scene.FailsOnlyWith(Code::AdditiveMismatch, node));
}

} // namespace control_rig_node_asset_tests
