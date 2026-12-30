#include "AnimationCallTestScene.h"

#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <Core/Move.h>

// Layer 노드의 컴파일, 진단과 핀 맞추기다(Docs/Design/AnimationGraph 19.8절). 부르는 노드와 함께
// 쓰는 규칙은 AnimationCallDiagnosticTests가 본다.
namespace animation_layer_node_tests {

using namespace animation_graph_tools_test;

constexpr StringView Base[] = {"Base"};
constexpr float Duration = 0.5f;

struct LayerSettings {
    Guid graph = CalledGraphId;
    StringView name = "Upper";
    float blendDuration = Duration;
};

Array<uint8> LayerOf(ToolsEnv& env, Span<const StringView> inputs = {},
                     const LayerSettings& settings = {}) noexcept {
    AnimationLayerProperties properties(env.Memory());
    properties.name = settings.name.IsEmpty() ? Name() : env.N(settings.name);
    properties.graph = {settings.graph};
    properties.blendDuration = settings.blendDuration;
    properties.blendProfile = env.N("Arms");
    for (const StringView input : inputs) {
        CHECK(properties.inputs.TryPushBack(env.N(input)));
    }

    return env.Save(properties);
}

// 결과가 Layer 노드를 읽는다. 입력마다 기준 자세를 잇는다.
Guid ShowLayer(CallDocument& scene, Span<const StringView> inputs = {},
               const LayerSettings& settings = {}) noexcept {
    const Guid layer = scene.Add(AnimationLayerNodeKey, LayerOf(scene.env, inputs, settings));
    for (const StringView input : inputs) {
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", layer, input);
    }

    scene.Connect(layer, CallOutputPin, scene.Add(AnimationOutputNodeKey), "Result");
    return layer;
}

// 컴파일한 프로그램의 하나뿐인 부르는 노드가 LayerOf의 설정을 갖는지다.
void CheckSettings(CallDocument& scene, usize inputs) noexcept {
    const auto data = scene.Load();
    REQUIRE(data);
    REQUIRE(data->program->Calls().Size() == 1);
    const AnimationCallSettings& settings = *data->program->Calls()[0].settings;
    CHECK(settings.isLayer && settings.inputs.Size() == inputs);
    CHECK(settings.name == scene.env.N("Upper"));
    CHECK(settings.blendDuration == Duration);
    CHECK(settings.blendProfile == scene.env.N("Arms"));
}

TEST(AnimationLayerNode_Program) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    scene.Takes("Base");
    (void)ShowLayer(scene, Base);
    REQUIRE(scene.IsQuiet());
    CheckSettings(scene, 1);
}

// 부르는 노드와 같은 확인을 받는다.
TEST(AnimationLayerNode_Diagnostics) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CallDocument scene(env);
        const Guid layer = ShowLayer(scene, {}, {.graph = Guid{}});
        CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, layer));
    }

    {
        CallDocument scene(env);
        const Guid layer = ShowLayer(scene, {}, {.name = ""});
        CHECK(scene.FailsOnlyWith(Code::EmptyName, layer));
    }

    {
        // 기본 그래프의 입력은 문서로 확인한다.
        CallDocument scene(env);
        const Guid layer = ShowLayer(scene, Base);
        CHECK(scene.FailsAt(Code::CallUnknownPin, layer, "Base"));
    }

    {
        CallDocument scene(env);
        scene.signature.recursive = true;
        const Guid layer = ShowLayer(scene);
        CHECK(scene.FailsOnlyWith(Code::RecursiveGraph, layer));
    }

    {
        CallDocument scene(env);
        const Guid layer = ShowLayer(scene, {}, {.blendDuration = -0.1f});
        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, layer));
    }

    // 경로가 하나를 가리키도록 부르는 노드와도 이름이 겹칠 수 없다.
    CallDocument scene(env);
    const Guid call =
        scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, {}, {}, "upper"));
    const Guid layer = scene.Add(AnimationLayerNodeKey, LayerOf(env));
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(call, CallOutputPin, blend, "A");
    scene.Connect(layer, CallOutputPin, blend, "B");
    scene.Show(blend);
    CHECK(!scene.Compile());
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::DuplicateCall));
}

// 핀을 맞춰도 섞는 설정은 남는다.
TEST(AnimationLayerNode_SyncKeepsTheBlend) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    const Guid layer = ShowLayer(scene);
    scene.Takes("Base");
    Array<uint8> properties(env.Memory());
    const auto changed =
        SyncAnimationCallPins(scene.Node(layer), env.documentNodes.Catalog(), scene.signature,
                              env.assets.names, env.Memory(), properties);
    REQUIRE(changed);
    CHECK(changed.Value());
    scene.Node(layer).properties.bytes = Move(properties);
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", layer, "Base");
    REQUIRE(scene.IsQuiet());
    CheckSettings(scene, 1);
}

} // namespace animation_layer_node_tests
