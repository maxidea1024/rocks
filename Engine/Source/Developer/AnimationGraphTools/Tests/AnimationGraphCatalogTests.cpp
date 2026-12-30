#include "AnimationGraphSumNode.h"
#include "AnimationGraphToolsTestEnv.h"

// 실행 등록표의 노드를 문서의 노드 종류로 등록하는 시험이다(Docs/Design/AnimationGraph 13.3절).
namespace animation_graph_catalog_tests {

using namespace animation_graph_tools_test;

const nodegraph::RegisteredNodeType* FindType(ToolsEnv& env, StringView key) noexcept {
    return env.documentNodes.Registry().FindNodeType(env.N(AnimationGraphDomainName), env.N(key));
}

TEST(AnimationGraphCatalog_RegistersEveryNode) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const AnimationGraphCatalog& catalog = env.documentNodes.Catalog();
    CHECK(catalog.IsRegistered() && catalog.IsCurrent());
    for (const RegisteredAnimationNode& node : env.nodes.Nodes()) {
        const nodegraph::RegisteredNodeType* registered = FindType(env, node.type.key);
        REQUIRE(registered != nullptr);
        CHECK(registered->descriptor.schemaVersion == node.type.version);
        // 그래프와 함께 생기는 노드는 메뉴에 나오지 않고, 지우거나 복사할 수 없다.
        const bool builtWithGraph = node.type.kind == AnimationNodeKind::Output ||
                                    node.type.kind == AnimationNodeKind::StateEntry ||
                                    node.type.kind == AnimationNodeKind::ConditionOutput;
        CHECK(registered->descriptor.menu.displayName ==
              (builtWithGraph ? StringView() : node.type.displayName));
        CHECK((registered->descriptor.capabilities == nodegraph::NodeCapabilities::None) ==
              builtWithGraph);
        CHECK(registered->descriptor.ownedGraphs.Size() == node.type.ownedGraphs.Size());
        CHECK(registered->descriptor.staticPins.Size() == node.type.pins.Size());
        const AnimationNodeType* found = catalog.Find(env.N(node.type.key));
        CHECK(found != nullptr && found->key == node.type.key);
        CHECK(catalog.FindName(node.type.key) == env.N(node.type.key));
    }

    CHECK(catalog.Find(env.N("Test.Missing")) == nullptr);
    CHECK(catalog.FindName("Test.Missing").IsNone());
    CHECK(catalog.ConversionType(AnimationPinType::Bool, AnimationPinType::Int) ==
          env.N("Animation.Convert.BoolToInt"));
    CHECK(catalog.ConversionType(AnimationPinType::Float, AnimationPinType::Int).IsNone());
}

// 상태에는 전이가 여럿 들어오고, 전이의 출발은 하나다.
TEST(AnimationGraphCatalog_StructuralPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView key;
        StringView pin;
        uint16 maxEdges;
    };

    const Case cases[] = {
        {AnimationStateNodeKey, "In", nodegraph::UnlimitedEdges},
        {AnimationStateNodeKey, "Out", nodegraph::UnlimitedEdges},
        {AnimationStateJunctionNodeKey, "In", nodegraph::UnlimitedEdges},
        {AnimationStateAliasNodeKey, "In", nodegraph::UnlimitedEdges},
        {AnimationStateTransitionNodeKey, "From", 1},
        {AnimationStateTransitionNodeKey, "To", nodegraph::UnlimitedEdges},
        {AnimationStateEntryNodeKey, "Out", nodegraph::UnlimitedEdges},
    };
    for (const Case& each : cases) {
        const nodegraph::RegisteredNodeType* type = FindType(env, each.key);
        REQUIRE(type != nullptr);
        bool found = false;
        for (const nodegraph::PinDescriptor& pin : type->descriptor.staticPins) {
            if (pin.key != env.N(each.pin)) {
                continue;
            }

            found = true;
            CHECK(pin.kind == nodegraph::PinKind::Structural && pin.maxEdges == each.maxEdges);
            CHECK(pin.valuePolicy == nodegraph::PinValuePolicy::Hidden);
        }

        CHECK(found);
    }

    const nodegraph::RegisteredNodeType* transition =
        FindType(env, AnimationStateTransitionNodeKey);
    CHECK(nodegraph::HasCapability(transition->descriptor.capabilities,
                                   nodegraph::NodeCapabilities::RequiresBothEnds));
}

TEST(AnimationGraphCatalog_LifeCycle) {
    asset_test::AssetEnv assets;
    REQUIRE(assets.Ready());
    AnimationNodeRegistry nodes(assets.allocator);
    REQUIRE(RegisterBuiltInAnimationNodes(nodes));
    nodegraph::NodeTypeRegistry registry(assets.allocator, assets.names);
    REQUIRE(registry.Initialize());
    AnimationGraphCatalog catalog(assets.allocator, nodes);
    const auto early = catalog.Sync(registry);
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    const auto nothing = catalog.Unregister(registry);
    CHECK(!nothing && nothing.Error() == ErrorCode::NotFound);
    REQUIRE(catalog.Register(registry));
    const auto twice = catalog.Register(registry);
    CHECK(!twice && twice.Error() == ErrorCode::AlreadyExists);
    REQUIRE(catalog.Unregister(registry));
    CHECK(!catalog.IsRegistered() && catalog.Domain().IsNone());
    // 다시 등록할 수 있다.
    REQUIRE(catalog.Register(registry));
    CHECK(catalog.Unregister(registry));
}

TEST(AnimationGraphCatalog_SyncFollowsGameModules) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const AnimationGraphCatalog& catalog = env.documentNodes.Catalog();
    auto id = env.nodes.Register(SumNode(), ModuleLease());
    REQUIRE(id);
    CHECK(!catalog.IsCurrent() && FindType(env, SumNodeKey) == nullptr);
    REQUIRE(env.documentNodes.Update());
    CHECK(catalog.IsCurrent() && FindType(env, SumNodeKey) != nullptr);

    // 모듈을 다시 올리면 같은 키의 새 서술이다.
    AnimationNodeType reloaded = SumNode();
    reloaded.displayName = "Total";
    REQUIRE(env.nodes.Unregister(id.Value()));
    id = env.nodes.Register(reloaded, ModuleLease());
    REQUIRE(id);
    REQUIRE(env.documentNodes.Update());
    const nodegraph::RegisteredNodeType* found = FindType(env, SumNodeKey);
    REQUIRE(found != nullptr);
    CHECK(found->descriptor.menu.displayName == StringView("Total"));

    REQUIRE(env.nodes.Unregister(id.Value()));
    REQUIRE(env.documentNodes.Update());
    CHECK(FindType(env, SumNodeKey) == nullptr && catalog.Find(env.N(SumNodeKey)) == nullptr);
    // 엔진의 노드는 남는다.
    CHECK(FindType(env, AnimationOutputNodeKey) != nullptr);
}

TEST(AnimationGraphCatalog_PinsFollowTheProperties) {
    ToolsEnv env;
    REQUIRE(env.ready);
    REQUIRE(env.nodes.Register(SumNode(), ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    GraphScene scene(env);
    const Guid sum = scene.Add(SumNodeKey, SumInputCount(env, 2));
    nodegraph::PinList pins(env.Memory());
    REQUIRE(env.documentNodes.Registry().CollectPins(scene.document, scene.Main(), scene.Node(sum),
                                                     pins));
    CHECK(pins.Find(env.N("Result")) != nullptr);
    CHECK(pins.Find(env.N("In1")) != nullptr && pins.Find(env.N("In2")) == nullptr);

    scene.SetPin(sum, "In0", env.FloatValue(2.0f));
    scene.Connect(scene.Add("Animation.Constant.Float", env.FloatValue(3.0f)), "Value", sum, "In1");
    scene.AddWeightOutput(sum, "Result");
    CHECK(scene.Weight() == 5.0f);

    // 핀을 정할 수 없는 속성이다.
    GraphScene broken(env);
    const Guid tooMany = broken.Add(SumNodeKey, SumInputCount(env, 4));
    broken.AddWeightOutput(tooMany, "Result");
    CHECK(!broken.Compile());
    CHECK(broken.program.IsEmpty() && !broken.diagnostics.items.IsEmpty());
}

} // namespace animation_graph_catalog_tests
