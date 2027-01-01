// 노드 등록과 계산 계획의 시험이다(Docs/Design/Foliage 15.4절, 15.6절).
#include "PlantGraphToolsTestEnv.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/GraphReadView.h>
#include <PlantGraph/Nodes/PlantCarveSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantScaleSettings.generated.h>

namespace rocks::test::plant_graph_plan_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

// 씨앗에서 Scale까지 셋을 이은 문서다.
struct Chain {
    explicit Chain(PlantToolsEnv& env) noexcept : document(env) {
        scatter = document.Add(PlantPointScatterNode);
        seeds = document.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds");
        scale = document.AddAfter(seeds, "Plant.Scale");
    }

    PlantTestDocument document;
    Guid scatter;
    Guid seeds;
    Guid scale;
};

} // namespace

TEST(PlantGraphCatalog_DescribesEveryNode) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    const PlantGraphCatalog& catalog = env.nodes.Catalog();
    const nodegraph::GraphSchema* schema = env.nodes.Registry().FindSchema(catalog.Domain());
    REQUIRE(schema != nullptr);
    PlantTestDocument document(env);
    const nodegraph::GraphReadView view(document.document, env.nodes.Registry());
    for (const PlantNodeType& type : PlantNodeTypes()) {
        const Name name = catalog.TypeName(type.type);
        CHECK(catalog.Find(name) == &type);
        CHECK(!type.displayName.IsEmpty() && !type.tooltip.IsEmpty());
        const nodegraph::RegisteredNodeType* registered =
            env.nodes.Registry().FindNodeType(catalog.Domain(), name);
        REQUIRE(registered != nullptr);
        // 설정을 따르는 입력 핀은 노드마다 다르다.
        const usize inputs = type.openInputs == nullptr ? type.inputs.Size() : 0;
        CHECK(registered->descriptor.staticPins.Size() == inputs + (type.hasOutput ? 1 : 0));
        CHECK((registered->descriptor.dynamicPins == nullptr) == (type.openInputs == nullptr));

        // 새 노드의 설정은 읽을 수 있는 기본값이다.
        Array<uint8> bytes(env.allocator);
        CHECK(schema->WriteNewNodeProperties(view, registered->descriptor, nullptr, env.allocator,
                                             bytes));
        PlantGraphProblem problem{.kind = PlantGraphProblemKind::BadSettings};
        auto work = type.makeWork({env.allocator, env.objects, env.objects.OwnerAccess(),
                                   bytes.View(), nullptr, &problem});
        // 에셋을 고르기 전에는 계산할 것이 없는 노드다. 까닭을 알린다.
        auto expected = PlantGraphProblemKind::BadSettings;
        if (type.output == PlantPinType::PlantProfile) {
            expected = PlantGraphProblemKind::BadSurface;
        } else if (type.output == PlantPinType::BarkSheet) {
            expected = PlantGraphProblemKind::BarkNoStrips;
        }

        CHECK(work.IsOk() == (expected == PlantGraphProblemKind::BadSettings));
        CHECK(problem.kind == expected);
    }

    CHECK(catalog.Find(env.Intern("Plant.Missing")) == nullptr);
}

// 새 그래프의 두 노드는 이어져 있고 그대로 계산할 수 있다.
TEST(PlantGraphSchema_StartsWithASeed) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    nodegraph::GraphDocumentLayout layout(env.allocator);
    nodegraph::GraphLayout mainLayout(env.allocator);
    mainLayout.graph = PlantMainGraphId;
    REQUIRE(layout.graphs.TryPushBack(Move(mainLayout)));
    nodegraph::SeededGraphIdSource ids(7, PlantMainGraphId);
    nodegraph::GraphCommandList commands(env.allocator);
    const nodegraph::GraphSchema& schema =
        *env.nodes.Registry().FindSchema(env.nodes.Catalog().Domain());
    REQUIRE(schema.CreateDefaultNodes(nodegraph::GraphRole::Collapsed, 0, PlantMainGraphId, ids,
                                      commands));
    CHECK(commands.Size() == 0);
    REQUIRE(
        schema.CreateDefaultNodes(nodegraph::GraphRole::Main, 0, PlantMainGraphId, ids, commands));
    nodegraph::GraphMutator mutator(document.document, layout, env.nodes.Registry(), ids);
    REQUIRE(mutator.Initialize());
    REQUIRE(mutator.Execute(1, mutator.Revision(), commands));
    REQUIRE(document.Main().nodes.Size() == 2 && document.Main().edges.Size() == 1);
    const Guid stem = document.Main().edges[0].toNode;
    REQUIRE(document.Build(stem));
    PlantGraphRunner runner(env.allocator);
    PlantGraphRunner::Output output(env.allocator);
    REQUIRE(runner.Run(document.plan, CancelToken(), output));
    CHECK(output.values[0].Skeleton().points.Size() == 1);
}

TEST(PlantGraphSchema_ConnectsOnlyTheSameKindWithoutALoop) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    const Guid scatter = document.Add(PlantPointScatterNode);
    const Guid scale = document.Add("Plant.Scale");
    const Guid carve = document.AddAfter(scale, "Plant.Carve");
    const nodegraph::GraphReadView view(document.document, env.nodes.Registry());
    const nodegraph::GraphSchema& schema =
        *env.nodes.Registry().FindSchema(env.nodes.Catalog().Domain());
    const auto judge = [&](Guid from, PlantPinType fromType, Guid to) noexcept {
        const Name out = env.Intern("Out");
        const Name in = env.Intern("Skeleton");
        const nodegraph::PinDescriptor fromPin =
            nodegraph::OutputPin(out, static_cast<nodegraph::PinTypeId>(fromType), "Out");
        const nodegraph::PinDescriptor toPin = nodegraph::InputPin(
            in, static_cast<nodegraph::PinTypeId>(PlantPinType::Skeleton), "Skeleton");
        nodegraph::ConnectQuery query;
        query.graph = &document.Main();
        query.from = {from, out};
        query.to = {to, in};
        query.fromPin = &fromPin;
        query.toPin = &toPin;
        return schema.CanConnect(view, query);
    };
    CHECK(judge(carve, PlantPinType::Skeleton, document.Add("Plant.Slope")).action ==
          nodegraph::ConnectAction::Make);
    const nodegraph::ConnectVerdict mixed = judge(scatter, PlantPinType::Seeds, scale);
    CHECK(mixed.action == nodegraph::ConnectAction::Deny &&
          !schema.ConnectReasonMessage(mixed.reasonCode).IsEmpty());
    const nodegraph::ConnectVerdict loop = judge(carve, PlantPinType::Skeleton, scale);
    CHECK(loop.action == nodegraph::ConnectAction::Deny && loop.reasonCode != mixed.reasonCode);
}

TEST(PlantGraphPlan_OrdersOnlyTheNodesOfTheTarget) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Chain chain(env);
    // 고른 노드와 이어지지 않은 노드는 잘못이 있어도 보지 않는다.
    chain.document.Add("Plant.Carve");
    REQUIRE(chain.document.Build(chain.scale));
    const Span<const PlantGraphPlan::Step> steps = chain.document.plan.Steps();
    REQUIRE(steps.Size() == 3);
    CHECK(steps[0].node == chain.scatter && steps[1].node == chain.seeds);
    CHECK(steps[2].node == chain.scale && steps[2].graph == PlantMainGraphId);
    CHECK(steps[2].inputs.Size() == 1 && steps[2].inputs[0].step == 1);
    CHECK(chain.document.plan.Targets().Size() == 1 && chain.document.plan.Targets()[0] == 2);

    // 여러 노드를 고르면 함께 쓰는 앞 노드는 한 번만 담긴다.
    const Guid carve = chain.document.AddAfter(chain.seeds, "Plant.Carve");
    const Guid targets[] = {carve, chain.scale, chain.seeds};
    REQUIRE(chain.document.Build(targets));
    CHECK(chain.document.plan.Steps().Size() == 4);
    CHECK(chain.document.plan.Targets().Size() == 3 && chain.document.plan.Targets()[2] == 1);
}

TEST(PlantGraphPlan_FingerprintFollowsTheSettingsAndTheInputs) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Chain chain(env);
    REQUIRE(chain.document.Build(chain.scale));
    const ContentHash scatter = chain.document.plan.Steps()[0].fingerprint;
    const ContentHash scale = chain.document.plan.Steps()[2].fingerprint;

    chain.document.SetFloat<PlantScaleSettings>(chain.scale, "scale", 2.0f);
    REQUIRE(chain.document.Build(chain.scale));
    CHECK(chain.document.plan.Steps()[0].fingerprint == scatter);
    const ContentHash larger = chain.document.plan.Steps()[2].fingerprint;
    CHECK(larger != scale);

    chain.document.SetInteger<PlantPointScatterSettings>(chain.scatter, "count", 3);
    REQUIRE(chain.document.Build(chain.scale));
    CHECK(chain.document.plan.Steps()[0].fingerprint != scatter);
    CHECK(chain.document.plan.Steps()[2].fingerprint != larger);
}

TEST(PlantGraphPlan_PassesThroughReroutes) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    const Guid scatter = document.Add(PlantPointScatterNode);
    const Guid first = document.Add("Graph.Reroute");
    const Guid second = document.Add("Graph.Reroute");
    const Guid seeds = document.Add(PlantSeedGeneratorNode);
    document.Connect(scatter, "Out", first, "In");
    document.Connect(first, "Out", second, "In");
    document.Connect(second, "Out", seeds, "Seeds");
    REQUIRE(document.Build(seeds));
    CHECK(document.plan.Steps().Size() == 2);
    REQUIRE(document.Build(second));
    CHECK(document.plan.Steps().Size() == 1 && document.plan.Steps()[0].node == scatter);
}

TEST(PlantGraphPlan_NamesTheNodeOfAProblem) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    {
        PlantTestDocument document(env);
        const Guid scale = document.Add("Plant.Scale");
        CHECK(document.FailsWith(scale, PlantGraphProblemKind::MissingInput, scale));
    }
    {
        PlantTestDocument document(env);
        const Guid unknown = document.Add("Plant.Removed");
        const Guid scale = document.AddAfter(unknown, "Plant.Scale");
        CHECK(document.FailsWith(scale, PlantGraphProblemKind::UnknownNode, unknown));
        CHECK(document.FailsWith(unknown, PlantGraphProblemKind::UnknownNode, unknown));
    }
    {
        // 씨앗을 뼈대 입력에 이었다.
        PlantTestDocument document(env);
        const Guid scatter = document.Add(PlantPointScatterNode);
        const Guid scale = document.AddAfter(scatter, "Plant.Scale");
        CHECK(document.FailsWith(scale, PlantGraphProblemKind::BadConnection, scale));
    }
    {
        PlantTestDocument document(env);
        const Guid scatter = document.Add(PlantPointScatterNode);
        const Guid seeds = document.Add(PlantSeedGeneratorNode);
        document.Connect(scatter, "Gone", seeds, "Seeds");
        CHECK(document.FailsWith(seeds, PlantGraphProblemKind::BadConnection, seeds));
    }
    {
        PlantTestDocument document(env);
        const Guid first = document.Add("Plant.Scale");
        const Guid second = document.AddAfter(first, "Plant.Carve");
        document.Connect(second, "Out", first, "Skeleton");
        CHECK(document.FailsWith(second, PlantGraphProblemKind::Cycle, second));
    }
    {
        PlantTestDocument document(env);
        const Guid first = document.Add("Graph.Reroute");
        const Guid second = document.Add("Graph.Reroute");
        document.Connect(first, "Out", second, "In");
        document.Connect(second, "Out", first, "In");
        CHECK(document.FailsWith(first, PlantGraphProblemKind::Cycle, first));
    }
    {
        // 다른 struct의 Record와 범위를 벗어난 값이다.
        Chain chain(env);
        chain.document.SetFloat<PlantCarveSettings>(chain.scale, "carve", 0.5f);
        CHECK(
            chain.document.FailsWith(chain.scale, PlantGraphProblemKind::BadSettings, chain.scale));
        chain.document.SetFloat<PlantScaleSettings>(chain.scale, "scale", -1.0f);
        CHECK(
            chain.document.FailsWith(chain.scale, PlantGraphProblemKind::BadSettings, chain.scale));
        CHECK(chain.document.problems[0].error != ErrorCode::None);
    }
    {
        PlantTestDocument document(env);
        document.document.domain = env.Intern("Texture");
        const Guid scatter = document.Add(PlantPointScatterNode);
        CHECK(document.FailsWith(scatter, PlantGraphProblemKind::BadDocument, Guid{}));
    }
}

TEST(PlantGraphPlan_ReportsEveryProblemAtOnce) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    const Guid carve = document.Add("Plant.Carve");
    const Guid scale = document.AddAfter(carve, "Plant.Scale");
    document.SetFloat<PlantScaleSettings>(scale, "scale", -1.0f);
    CHECK(!document.Build(scale));
    REQUIRE(document.problems.Size() == 2);
    CHECK(document.problems[0].kind == PlantGraphProblemKind::MissingInput);
    CHECK(document.problems[1].kind == PlantGraphProblemKind::BadSettings);
}

TEST(PlantGraphPlan_RefusesANodeThatIsNotInTheDocument) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Chain chain(env);
    auto built = chain.document.Build(Guid{1, 2});
    CHECK(!built && built.Error() == ErrorCode::NotFound && chain.document.problems.IsEmpty());
}

// 씨앗 자리에서 접힌 노드를 지나 Scale까지 이은 문서다. 접힌 노드 안에는 Seed Generator가 있다.
struct CollapsedChain {
    explicit CollapsedChain(PlantToolsEnv& env) noexcept : document(env) {
        scatter = document.Add(PlantPointScatterNode);
        collapsed = document.AddAfter(scatter, nodegraph::CollapsedNodeTypeName, "Places");
        scale = document.Add("Plant.Scale");
        document.Connect(collapsed, "Plants", scale, "Skeleton");
        inside = document.AddInside(collapsed);
        seeds = document.Add(PlantSeedGeneratorNode, inside.graph);
        document.Connect(inside.entry, "Places", seeds, "Seeds", inside.graph);
        document.Connect(seeds, "Out", inside.exit, "Plants", inside.graph);
    }

    PlantTestDocument document;
    PlantTestDocument::Inside inside;
    Guid scatter;
    Guid collapsed;
    Guid seeds;
    Guid scale;
};

TEST(PlantGraphPlan_OpensCollapsedNodes) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    CollapsedChain chain(env);
    PlantTestDocument& document = chain.document;
    REQUIRE(document.isReady && document.Build(chain.scale));
    REQUIRE(document.plan.Steps().Size() == 3);
    CHECK(document.plan.Steps()[1].node == chain.seeds);
    CHECK(document.plan.Steps()[1].graph == chain.inside.id);

    // 안의 문제는 안의 그래프로 알린다.
    nodegraph::NodePropertyWriter writer(env.allocator,
                                         GeneratedType<PlantScaleSettings>::Schema());
    document.SetRecord(chain.seeds, writer.Finish());
    CHECK(document.FailsWith(chain.scale, PlantGraphProblemKind::BadSettings, chain.seeds));
    CHECK(document.problems[0].graph == chain.inside.id);
    CHECK(document.problems[0].error != ErrorCode::None);
}

// 접힌 노드와 그 경계를 고르면 그 값을 내는 노드를 보인다.
TEST(PlantGraphPlan_ShowsWhatACollapsedNodeGives) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    CollapsedChain chain(env);
    PlantTestDocument& document = chain.document;
    const auto shown = [&document](Guid target) noexcept {
        if (!document.Build(target)) {
            return Guid{};
        }

        return document.plan.Steps()[document.plan.Targets()[0]].node;
    };
    CHECK(shown(chain.collapsed) == chain.seeds);
    CHECK(shown(chain.inside.exit) == chain.seeds);
    CHECK(shown(chain.seeds) == chain.seeds);
    CHECK(shown(chain.inside.entry) == chain.scatter);

    // 접힌 노드 안의 접힌 노드가 들어온 것을 그대로 내보낸다.
    const Guid outer = document.Add(nodegraph::CollapsedNodeTypeName);
    document.Connect(chain.scale, "Out", outer, "Places");
    const PlantTestDocument::Inside middle = document.AddInside(outer, "Skeleton");
    const Guid inner = document.Add(nodegraph::CollapsedNodeTypeName, middle.graph);
    document.Connect(middle.entry, "Places", inner, "Places", middle.graph);
    document.Connect(inner, "Plants", middle.exit, "Plants", middle.graph);
    const PlantTestDocument::Inside deepest = document.AddInside(inner, "Skeleton");
    document.Connect(deepest.entry, "Places", deepest.exit, "Plants", deepest.graph);
    REQUIRE(document.isReady);
    CHECK(shown(outer) == chain.scale && shown(inner) == chain.scale);
    CHECK(shown(deepest.exit) == chain.scale);
    const Guid last = document.Add("Plant.Carve");
    document.Connect(outer, "Plants", last, "Skeleton");
    REQUIRE(document.Build(last));
    CHECK(document.plan.Steps().Size() == 4);
}

TEST(PlantGraphPlan_NamesTheCollapsedNodeOfAProblem) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    {
        // 안쪽 출력에 이은 것이 없다.
        PlantTestDocument document(env);
        const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
        const PlantTestDocument::Inside inside = document.AddInside(collapsed);
        CHECK(document.FailsWith(collapsed, PlantGraphProblemKind::MissingInput, inside.exit));
        CHECK(document.problems[0].graph == inside.id);
        // 안쪽 입력이 오는 바깥 연결이 없다.
        CHECK(document.FailsWith(inside.entry, PlantGraphProblemKind::MissingInput, collapsed));
        CHECK(document.problems[0].graph == PlantMainGraphId);
        document.document.graphs[inside.graph].outputs.Clear();
        CHECK(document.FailsWith(collapsed, PlantGraphProblemKind::NoOutput, collapsed));
    }
    {
        // 경계만으로 된 순환이다.
        PlantTestDocument document(env);
        const Guid collapsed = document.Add(nodegraph::CollapsedNodeTypeName);
        const PlantTestDocument::Inside inside = document.AddInside(collapsed, "Skeleton");
        document.Connect(inside.entry, "Places", inside.exit, "Plants", inside.graph);
        document.Connect(collapsed, "Plants", collapsed, "Places");
        CHECK(document.FailsWith(collapsed, PlantGraphProblemKind::Cycle, collapsed));
        // 그 뒤의 노드를 골라도 빠진 입력이 아니라 순환이다.
        const Guid after = document.Add("Plant.Scale");
        document.Connect(collapsed, "Plants", after, "Skeleton");
        CHECK(document.FailsWith(after, PlantGraphProblemKind::Cycle, collapsed));
        CHECK(document.problems[0].graph == PlantMainGraphId);
    }
    {
        // 접힌 노드 안의 접힌 노드가 꺼져 있다. 그것이 든 그래프로 알린다.
        CollapsedChain chain(env);
        PlantTestDocument& document = chain.document;
        const Guid inner = document.Add(nodegraph::CollapsedNodeTypeName, chain.inside.graph);
        document.document.graphs[chain.inside.graph].nodes.Last().enableState =
            nodegraph::NodeEnableState::Disabled;
        document.AddInside(inner);
        CHECK(document.FailsWith(chain.scale, PlantGraphProblemKind::CollapsedDisabled, inner));
        CHECK(document.problems[0].graph == chain.inside.id);

        // 펼 수 없는 것을 한 번에 모두 알린다.
        document.Connect(chain.scatter, "Out", chain.collapsed, "Places");
        CHECK(!document.Build(chain.scale));
        REQUIRE(document.problems.Size() == 2);
        CHECK(document.problems[0].node != document.problems[1].node);
    }
}

// 고른 노드와 이어지지 않은 접힌 노드는 펼 수 없어도 막지 않는다.
TEST(PlantGraphPlan_IgnoresCollapsedNodesItDoesNotNeed) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    CollapsedChain chain(env);
    PlantTestDocument& document = chain.document;
    const Guid other = document.AddAfter(chain.scatter, nodegraph::CollapsedNodeTypeName, "Places");
    document.Main().nodes.Last().enableState = nodegraph::NodeEnableState::Disabled;
    document.AddInside(other);
    REQUIRE(document.isReady && document.Build(chain.scale));
    CHECK(document.plan.Steps().Size() == 3);

    document.Connect(chain.scatter, "Out", chain.collapsed, "Places");
    CHECK(document.FailsWith(chain.scale, PlantGraphProblemKind::CollapsedManyEdges,
                             chain.collapsed));
}

} // namespace rocks::test::plant_graph_plan_file
