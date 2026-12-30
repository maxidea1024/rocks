#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationPlayRandomProperties.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.generated.h>
#include <AnimationGraph/Nodes/AnimationRandomEntry.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.h>
#include <Base/InitializerList.h>

// 무작위 재생과 커브 노드의 컴파일이다(Docs/Design/AnimationGraph 17.7, 17.8절).
namespace animation_asset_node_compile_tests {

using namespace animation_graph_tools_test;

inline constexpr Guid FirstClip{1, 1};
inline constexpr Guid SecondClip{1, 2};

// 클립마다 원소 하나인 무작위 재생의 속성이다.
Array<uint8> RandomClips(ToolsEnv& env, Span<const Guid> clips,
                         float blendDuration = 0.2f) noexcept {
    AnimationPlayRandomProperties properties(env.Memory());
    for (const Guid clip : clips) {
        AnimationRandomEntry entry;
        entry.clip = {clip};
        entry.blendDuration = blendDuration;
        CHECK(properties.entries.TryPushBack(entry));
    }

    return env.Save(properties);
}

// 무작위 재생을 출력에 잇고 그 노드를 돌려준다.
Guid AddRandomOutput(GraphScene& scene, const Array<uint8>& properties) noexcept {
    const Guid node = scene.Add(AnimationPlayRandomNodeKey, properties);
    scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    return node;
}

TEST(AnimationAssetNode_RandomUsesEveryClip) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const AnimationPoseSpace space :
         {AnimationPoseSpace::Pose, AnimationPoseSpace::LocalAdditive}) {
        GraphScene scene(env);
        scene.AddAsset(AnimationReferenceKind::Clip, FirstClip, space);
        scene.AddAsset(AnimationReferenceKind::Clip, SecondClip, space);
        const Guid clips[] = {FirstClip, SecondClip, FirstClip};
        const Guid node = scene.Add(AnimationPlayRandomNodeKey, RandomClips(env, clips));
        const Guid output = scene.Add(AnimationOutputNodeKey);
        if (space == AnimationPoseSpace::Pose) {
            scene.Connect(node, "Pose", output, "Result");
        } else {
            // 가산은 더해야 출력에 이을 수 있다.
            const Guid apply = scene.Add(AnimationApplyAdditiveNodeKey);
            scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", apply, "Base");
            scene.Connect(node, "Pose", apply, "Additive");
            scene.Connect(apply, "Pose", output, "Result");
        }

        REQUIRE(scene.Compile());
        CHECK(scene.diagnostics.items.IsEmpty());
        const auto data = scene.Load();
        REQUIRE(data);
        CHECK(data->program->References().Size() == 2);
        uint32 found = 0;
        for (const AnimationPoseNode& pose : data->program->Poses()) {
            if (pose.assets.IsEmpty()) {
                continue;
            }

            ++found;
            CHECK(pose.space == space && pose.assets.Size() == 2);
            CHECK(pose.assets[0] != pose.assets[1]);
        }

        CHECK(found == 1);
    }
}

TEST(AnimationAssetNode_RandomDiagnostics) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const Guid clips[] = {FirstClip, SecondClip};
    const auto addClips = [&](GraphScene& scene, AnimationPoseSpace second) noexcept {
        scene.AddAsset(AnimationReferenceKind::Clip, FirstClip);
        scene.AddAsset(AnimationReferenceKind::Clip, SecondClip, second);
    };
    {
        // 가산 클립과 보통 클립을 함께 넣었다.
        GraphScene scene(env);
        addClips(scene, AnimationPoseSpace::LocalAdditive);
        const Guid node = AddRandomOutput(scene, RandomClips(env, clips));
        CHECK(scene.FailsOnlyWith(Code::AdditiveMismatch, node));
    }

    {
        GraphScene scene(env);
        addClips(scene, AnimationPoseSpace::Pose);
        const Guid node = AddRandomOutput(scene, RandomClips(env, clips, -1.0f));
        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, node));
    }

    {
        GraphScene scene(env);
        const Guid node = AddRandomOutput(scene, RandomClips(env, {}));
        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, node));
    }

    {
        // 하나를 고르지 않았다.
        GraphScene scene(env);
        addClips(scene, AnimationPoseSpace::Pose);
        const Guid missing[] = {FirstClip, Guid{}};
        const Guid node = AddRandomOutput(scene, RandomClips(env, missing));
        CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, node));
    }

    {
        // 고르지 않은 원소가 있어도 고른 클립의 문제는 그 노드에서 알린다.
        GraphScene scene(env);
        scene.AddAsset(AnimationReferenceKind::Clip, FirstClip, AnimationPoseSpace::Pose, 0, false);
        const Guid missing[] = {FirstClip, Guid{}};
        const Guid node = AddRandomOutput(scene, RandomClips(env, missing));
        CHECK(!scene.Compile());
        REQUIRE(scene.diagnostics.items.Size() == 2);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::UnresolvedAsset) &&
              scene.diagnostics.items[0].node == node);
        CHECK(scene.diagnostics.items[1].code == static_cast<uint32>(Code::SkeletonMismatch) &&
              scene.diagnostics.items[1].node == node);
    }
}

Array<uint8> ModifiedCurves(ToolsEnv& env, StringView first, StringView second) noexcept {
    AnimationModifyCurvesProperties properties(env.Memory());
    for (const StringView name : {first, second}) {
        CHECK(properties.curves.TryPushBack(name.IsEmpty() ? Name() : env.N(name)));
    }

    return env.Save(properties);
}

// 커브마다 값 핀이 있고 이름은 커브의 이름이다. 아직 적지 않은 이름은 번호로 보인다.
TEST(AnimationAssetNode_ModifyCurvesPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid node = scene.Add(AnimationModifyCurvesNodeKey, ModifiedCurves(env, "Smile", {}));
    nodegraph::PinList pins(env.Memory());
    REQUIRE(env.documentNodes.Registry().CollectPins(scene.document, scene.Main(), scene.Node(node),
                                                     pins));
    const auto* first = pins.Find(env.N("Value0"));
    const auto* second = pins.Find(env.N("Value1"));
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->displayName == "Smile" && second->displayName == "Value 1");
    CHECK(pins.Find(env.N("Source")) != nullptr && pins.Find(env.N("Alpha")) != nullptr);
    CHECK(pins.Find(env.N("Value2")) == nullptr);
}

TEST(AnimationAssetNode_CurveNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto connect = [](GraphScene& scene, Guid node) noexcept {
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", node, "Source");
        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    };
    {
        GraphScene scene(env);
        const Guid node =
            scene.Add(AnimationModifyCurvesNodeKey, ModifiedCurves(env, "Smile", "Blink"));
        connect(scene, node);
        CHECK(scene.Compile() && scene.diagnostics.items.IsEmpty() && scene.Load());
    }

    // 겹치거나 빈 이름이다.
    for (const StringView second : {StringView("smile"), StringView()}) {
        GraphScene scene(env);
        const Guid node =
            scene.Add(AnimationModifyCurvesNodeKey, ModifiedCurves(env, "Smile", second));
        connect(scene, node);
        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, node));

        AnimationRemoveCurvesProperties removed(env.Memory());
        REQUIRE(removed.curves.TryPushBack(env.N("Smile")) &&
                removed.curves.TryPushBack(second.IsEmpty() ? Name() : env.N(second)));
        GraphScene remove(env);
        const Guid removeNode = remove.Add(AnimationRemoveCurvesNodeKey, env.Save(removed));
        connect(remove, removeNode);
        CHECK(remove.FailsOnlyWith(Code::InvalidProperties, removeNode));
    }
}

} // namespace animation_asset_node_compile_tests
