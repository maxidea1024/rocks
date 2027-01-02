// Subgraph를 펼치는 시험이다(Docs/Design/Foliage 21.10절): 핀, 안쪽 값, 겹쳐 넣기, 두 번 넣기, 혼자
// 볼 때의 Preview, 펼칠 수 없는 까닭, 안쪽 문제의 자리.
#include "PlantGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <NodeGraph/GraphClone.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraph/Nodes/PlantScaleSettings.generated.h>
#include <PlantGraph/Nodes/PlantScaleSettings.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.generated.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.generated.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.h>
#include <PlantGraphTools/Export/PlantExportNodes.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>
#include <PlantGraphTools/Subgraph/PlantGraphPins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphRecord.h>

namespace rocks::test::plant_subgraph_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

AssetId GraphId(uint64 number) noexcept {
    return AssetId{Guid{0x5355424752415048ull, number}};
}

// 손으로 만든 그래프를 준다.
class TestGraphs final : public PlantSubgraphSource {
public:
    struct Item {
        AssetId id{};
        const nodegraph::GraphDocument* document = nullptr;
        Span<const PlantGraphParameter> parameters;
    };

    explicit TestGraphs(Allocator& allocator) noexcept : items(allocator) {
    }

    Result<void> Read(const SoftObjectRef<PlantGraph>& graph,
                      const Reader& reader) noexcept override {
        for (const Item& item : items) {
            if (item.id == graph.asset) {
                return reader.Execute(*item.document, item.parameters);
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<Item> items;
};

template <class Settings>
void WriteSettings(PlantToolsEnv& env, PlantTestDocument& document, Guid node,
                   const Settings& settings) noexcept {
    auto lease = env.types.AcquireValueType(GeneratedType<Settings>::Id(), TypeKind::Struct);
    document.isReady = document.isReady && lease.IsOk();
    if (lease) {
        document.SetRecord(node,
                           SaveStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                            lease.Value(), &settings));
    }
}

Guid AddPin(PlantToolsEnv& env, PlantTestDocument& document, StringView type, StringView name,
            PlantPinType carries, int32 priority = 0, usize graph = 0) noexcept {
    const Guid id = document.Add(type, graph);
    PlantGraphPinSettings settings(env.allocator);
    document.isReady = settings.name.TryAssign(name).IsOk() && document.isReady;
    settings.type = carries;
    settings.sortPriority = priority;
    WriteSettings(env, document, id, settings);
    return id;
}

// 안쪽 그래프다: Graph Input(Seeds) → Seed Generator → Scale → Graph Output(Skeleton).
struct InsideGraph {
    explicit InsideGraph(PlantToolsEnv& env) noexcept : graph(env) {
        entry = AddPin(env, graph, PlantGraphInputNodeType, "Places", PlantPinType::Seeds);
        seeds = graph.AddAfter(entry, PlantSeedGeneratorNode, "Seeds");
        scale = graph.AddAfter(seeds, "Plant.Scale");
        exit = AddPin(env, graph, PlantGraphOutputNodeType, "Plant", PlantPinType::Skeleton);
        graph.Connect(scale, "Out", exit, PlantGraphOutputPin);
    }

    PlantTestDocument graph;
    Guid entry{};
    Guid seeds{};
    Guid scale{};
    Guid exit{};
};

struct SubgraphTest {
    explicit SubgraphTest(PlantToolsEnv& environment) noexcept
        : env(environment), outer(environment), graphs(environment.allocator),
          problems(environment.allocator), resolved(environment.allocator),
          plan(environment.allocator) {
    }

    void Offer(uint64 number, const nodegraph::GraphDocument& document,
               Span<const PlantGraphParameter> parameters = {}) noexcept {
        outer.isReady = graphs.items.TryPushBack({GraphId(number), &document, parameters}).IsOk() &&
                        outer.isReady;
    }

    // document를 가리키고 그 핀을 적은 Subgraph 노드를 to에 더한다.
    Guid AddSubgraph(PlantTestDocument& to, uint64 number, const nodegraph::GraphDocument& document,
                     usize graph = 0) noexcept {
        const Guid id = to.Add(PlantSubgraphNodeType, graph);
        PlantSubgraphSettings settings(env.allocator);
        PlantGraphPins pins(env.allocator);
        to.isReady =
            ListPlantGraphPins(env.nodes, env.objects, env.objects.OwnerAccess(), document, pins)
                .IsOk() &&
            settings.graph.TryAssign(GraphId(number), StringView()).IsOk() && to.isReady;
        settings.inputs = Move(pins.inputs);
        settings.outputs = Move(pins.outputs);
        WriteSettings(env, to, id, settings);
        return id;
    }

    Name Key(Guid pin) noexcept {
        auto key = PlantSubgraphPinKey(env.names, pin);
        return key ? key.Value() : Name();
    }

    // 바깥 그래프: Point Scatter → Subgraph다.
    Guid AddFedSubgraph(const InsideGraph& inside, uint64 number) noexcept {
        const Guid scatter = outer.Add(PlantPointScatterNode);
        const Guid node = AddSubgraph(outer, number, inside.graph.document);
        ConnectKey(scatter, env.Intern("Out"), node, Key(inside.entry));
        return node;
    }

    void ConnectKey(Guid from, Name fromPin, Guid to, Name toPin, usize graph = 0) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromPin;
        edge.toNode = to;
        edge.toPin = toPin;
        outer.isReady =
            outer.document.graphs[graph].edges.TryPushBack(edge).IsOk() && outer.isReady;
    }

    Result<void> Open() noexcept {
        problems.Clear();
        auto built = resolved.Build(env.nodes, env.objects, env.objects.OwnerAccess(),
                                    outer.document, {}, {}, problems);
        return built ? resolved.OpenSubgraphs(env.nodes, env.objects, env.objects.OwnerAccess(),
                                              GraphId(1), graphs, problems)
                     : Move(built);
    }

    Result<void> Plan(Guid target) noexcept {
        auto built = Open();
        if (built) {
            built = plan.Build(env.nodes, env.objects, env.objects.OwnerAccess(),
                               resolved.Document(), {&target, 1}, problems);
        }

        for (PlantGraphProblem& problem : problems) {
            resolved.Origins().Explain(problem);
        }

        return built;
    }

    // 실패했고 문제가 node의 kind 하나인지다.
    bool FailsWith(Guid target, PlantGraphProblemKind kind, Guid node) noexcept {
        auto built = Plan(target);
        return !built && built.Error() == ErrorCode::InvalidArgument && problems.Size() == 1 &&
               problems[0].kind == kind && problems[0].node == node;
    }

    // 계획의 차례대로 적은 노드 종류다.
    bool HasSteps(Span<const StringView> types) noexcept {
        if (plan.Steps().Size() != types.Size()) {
            return false;
        }

        for (usize at = 0; at < types.Size(); ++at) {
            bool isFound = false;
            for (const nodegraph::Graph& graph : resolved.Document().graphs) {
                for (const nodegraph::GraphNode& node : graph.nodes) {
                    isFound = isFound || (node.id == plan.Steps()[at].node &&
                                          node.type == env.Intern(types[at]));
                }
            }

            if (!isFound) {
                return false;
            }
        }

        return true;
    }

    PlantToolsEnv& env;
    PlantTestDocument outer;
    TestGraphs graphs;
    Array<PlantGraphProblem> problems;
    PlantResolvedDocument resolved;
    PlantGraphPlan plan;
};

constexpr StringView OneTreeSteps[] = {PlantPointScatterNode, PlantSeedGeneratorNode,
                                       "Plant.Scale"};

} // namespace

// 핀은 차례 값, 이름의 차례로 나오고, 접은 노드 안의 것은 핀이 아니다.
TEST(PlantSubgraph_ListsThePins) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument graph(env);
    const Guid late = AddPin(env, graph, PlantGraphInputNodeType, "A", PlantPinType::Seeds, 1);
    const Guid second = AddPin(env, graph, PlantGraphInputNodeType, "C", PlantPinType::Gravity);
    const Guid first = AddPin(env, graph, PlantGraphInputNodeType, "B", PlantPinType::Mesh);
    const Guid output = AddPin(env, graph, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
    REQUIRE(graph.isReady);

    PlantGraphPins pins(env.allocator);
    REQUIRE(ListPlantGraphPins(env.nodes, env.objects, env.objects.OwnerAccess(), graph.document,
                               pins));
    REQUIRE(pins.inputs.Size() == 3 && pins.outputs.Size() == 1);
    CHECK(pins.inputs[0].id == first && pins.inputs[0].type == PlantPinType::Mesh);
    CHECK(pins.inputs[1].id == second && pins.inputs[1].name.View() == "C");
    CHECK(pins.inputs[2].id == late);
    CHECK(pins.outputs[0].id == output);
    CHECK(!pins.hasCollapsedPins);

    const auto inside = graph.AddInside(graph.Add(nodegraph::CollapsedNodeTypeName));
    (void)AddPin(env, graph, PlantGraphInputNodeType, "D", PlantPinType::Seeds, 0, inside.graph);
    PlantGraphPins again(env.allocator);
    REQUIRE(ListPlantGraphPins(env.nodes, env.objects, env.objects.OwnerAccess(), graph.document,
                               again));
    CHECK(again.hasCollapsedPins && again.inputs.Size() == 3);
    CHECK(AreSamePlantPins(pins.inputs, again.inputs));
    again.inputs[0].type = PlantPinType::Seeds;
    CHECK(!AreSamePlantPins(pins.inputs, again.inputs));
}

// 노드의 핀은 설정에 적힌 것이다.
TEST(PlantSubgraph_NodeHasTheListedPins) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    SubgraphTest test(env);
    const Guid node = test.AddSubgraph(test.outer, 2, inside.graph.document);
    REQUIRE(test.outer.isReady && inside.graph.isReady);

    nodegraph::PinList pins(env.allocator);
    const nodegraph::Graph& main = test.outer.Main();
    REQUIRE(main.nodes[0].id == node);
    REQUIRE(env.nodes.Registry().CollectPins(test.outer.document, main, main.nodes[0], pins));
    REQUIRE(pins.Size() == 2);
    const nodegraph::PinDescriptor* const input = pins.Find(test.Key(inside.entry));
    const nodegraph::PinDescriptor* const output = pins.Find(test.Key(inside.exit));
    REQUIRE(input != nullptr && output != nullptr);
    CHECK(input->direction == nodegraph::PinDirection::Input && input->displayName == "Places");
    CHECK(input->type == static_cast<nodegraph::PinTypeId>(PlantPinType::Seeds));
    CHECK(output->direction == nodegraph::PinDirection::Output && output->displayName == "Plant");
}

// 펼친 계획은 안쪽 노드를 직접 이은 계획과 같은 것을 계산한다.
TEST(PlantSubgraph_RunsTheInsideNodes) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    SubgraphTest test(env);
    test.Offer(2, inside.graph.document);
    const Guid node = test.AddFedSubgraph(inside, 2);
    const Guid after = test.outer.Add("Plant.Scale");
    test.ConnectKey(node, test.Key(inside.exit), after, env.Intern("Skeleton"));
    REQUIRE(test.outer.isReady && inside.graph.isReady);

    REQUIRE(test.Plan(node));
    CHECK(test.problems.IsEmpty());
    CHECK(test.HasSteps(OneTreeSteps));
    const ContentHash inner = test.plan.Steps()[2].fingerprint;

    PlantTestDocument flat(env);
    const Guid scatter = flat.Add(PlantPointScatterNode);
    const Guid scale =
        flat.AddAfter(flat.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds"), "Plant.Scale");
    REQUIRE(flat.isReady && flat.Build(scale));
    CHECK(flat.plan.Steps()[2].fingerprint == inner);

    REQUIRE(test.Plan(after));
    REQUIRE(test.plan.Steps().Size() == 4);
    CHECK(test.plan.Steps()[2].fingerprint == inner);
    CHECK(test.plan.Steps()[3].node == after);
}

// 출력이 여럿이면 고른 것만 계산한다.
TEST(PlantSubgraph_PeeksAtOneOutput) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    const Guid early =
        AddPin(env, inside.graph, PlantGraphOutputNodeType, "Early", PlantPinType::Skeleton, -1);
    inside.graph.Connect(inside.seeds, "Out", early, PlantGraphOutputPin);
    SubgraphTest test(env);
    test.Offer(2, inside.graph.document);
    const Guid node = test.AddFedSubgraph(inside, 2);
    REQUIRE(test.outer.isReady && inside.graph.isReady);

    const auto peek = [&](Guid pin) noexcept {
        if (!test.Open()) {
            return Guid{};
        }

        auto made = test.resolved.AddPeek(env.nodes, node, test.Key(pin));
        return made && test.plan.Build(env.nodes, env.objects, env.objects.OwnerAccess(),
                                       test.resolved.Document(), {&made.Value(), 1}, test.problems)
                   ? made.Value()
                   : Guid{};
    };
    const Guid first = peek(early);
    REQUIRE(first != Guid{} && first != node);
    CHECK(test.HasSteps({OneTreeSteps, 2}));
    // 다시 만들어도 같은 노드다.
    CHECK(peek(inside.exit) == first);
    // 펼친 노드의 핀도 형식을 안다.
    nodegraph::PinList pins(env.allocator);
    for (const nodegraph::GraphNode& opened : test.resolved.Document().graphs[0].nodes) {
        if (opened.id == node) {
            REQUIRE(env.nodes.Registry().CollectPins(
                test.resolved.Document(), test.resolved.Document().graphs[0], opened, pins));
        }
    }

    const nodegraph::PinDescriptor* const plant = pins.Find(test.Key(inside.exit));
    REQUIRE(plant != nullptr);
    CHECK(plant->type == static_cast<nodegraph::PinTypeId>(PlantPinType::Skeleton));
    CHECK(test.HasSteps(OneTreeSteps));
    CHECK(test.resolved.AddPeek(env.nodes, Guid{1, 99}, Name()).Error() == ErrorCode::NotFound);
}

// 고른 출력에서 난 문제도 안쪽의 자리를 안다.
TEST(PlantSubgraph_PeekFindsTheInsideProblem) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    inside.graph.document.graphs[0].edges.Clear();
    SubgraphTest test(env);
    test.Offer(2, inside.graph.document);
    const Guid node = test.AddSubgraph(test.outer, 2, inside.graph.document);
    REQUIRE(test.outer.isReady && inside.graph.isReady && test.Open());
    auto made = test.resolved.AddPeek(env.nodes, node, test.Key(inside.exit));
    REQUIRE(made);
    CHECK(!test.plan.Build(env.nodes, env.objects, env.objects.OwnerAccess(),
                           test.resolved.Document(), {&made.Value(), 1}, test.problems));
    REQUIRE(test.problems.Size() == 1);
    test.resolved.Origins().Explain(test.problems[0]);
    CHECK(test.problems[0].kind == PlantGraphProblemKind::MissingInput);
    CHECK(test.problems[0].node == node && test.problems[0].insideAsset == GraphId(2));
    // 출력 노드는 경계가 되어 그래프만 안다.
    CHECK(test.problems[0].insideNode == Guid{});
}

// 쓴 설정을 다시 읽으면 같다.
TEST(PlantSubgraph_KeepsTheRecord) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    PlantGraphPins pins(env.allocator);
    REQUIRE(ListPlantGraphPins(env.nodes, env.objects, env.objects.OwnerAccess(),
                               inside.graph.document, pins));
    PlantSubgraphSettings written(env.allocator);
    PlantParameterOverride value(env.allocator);
    const Guid valueId{1, 7};
    value.id = valueId;
    value.type = PlantParameterType::Integer;
    value.number = 3;
    REQUIRE(written.graph.TryAssign(GraphId(2), StringView()) &&
            written.overrides.TryPushBack(Move(value)));
    written.inputs = Move(pins.inputs);
    written.outputs = Move(pins.outputs);
    nodegraph::GraphNode node(env.allocator);
    REQUIRE(
        SavePlantSubgraph(env.objects, env.objects.OwnerAccess(), written, node.properties.bytes));
    PlantSubgraphSettings read(env.allocator);
    REQUIRE(LoadPlantSubgraph(env.objects, env.objects.OwnerAccess(), node, read));
    CHECK(read.graph.asset == GraphId(2) && read.overrides.Size() == 1);
    CHECK(read.overrides[0].id == valueId && read.overrides[0].number == 3.0);
    CHECK(AreSamePlantPins(read.inputs, written.inputs));
    CHECK(AreSamePlantPins(read.outputs, written.outputs));
}

// 같은 그래프를 이어서 두 번, 겹쳐서 두 번 넣는다.
TEST(PlantSubgraph_NestsAndRepeats) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    // 뼈대를 받아 한 번 줄이는 그래프다.
    PlantTestDocument shrink(env);
    const Guid in = AddPin(env, shrink, PlantGraphInputNodeType, "In", PlantPinType::Skeleton);
    const Guid scale = shrink.AddAfter(in, "Plant.Scale");
    const Guid out = AddPin(env, shrink, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
    shrink.Connect(scale, "Out", out, PlantGraphOutputPin);

    SubgraphTest test(env);
    test.Offer(2, shrink.document);
    // 그것을 두 번 잇는 그래프다.
    PlantTestDocument twice(env);
    const Guid twiceIn = AddPin(env, twice, PlantGraphInputNodeType, "In", PlantPinType::Skeleton);
    const Guid first = test.AddSubgraph(twice, 2, shrink.document);
    const Guid second = test.AddSubgraph(twice, 2, shrink.document);
    const Guid twiceOut =
        AddPin(env, twice, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
    const auto link = [&](Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromPin;
        edge.toNode = to;
        edge.toPin = toPin;
        twice.isReady = twice.Main().edges.TryPushBack(edge).IsOk() && twice.isReady;
    };
    link(twiceIn, env.Intern("Out"), first, test.Key(in));
    link(first, test.Key(out), second, test.Key(in));
    link(second, test.Key(out), twiceOut, env.Intern(PlantGraphOutputPin));
    test.Offer(3, twice.document);

    const Guid scatter = test.outer.Add(PlantPointScatterNode);
    const Guid seeds = test.outer.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds");
    const Guid a = test.AddSubgraph(test.outer, 3, twice.document);
    const Guid b = test.AddSubgraph(test.outer, 3, twice.document);
    test.ConnectKey(seeds, env.Intern("Out"), a, test.Key(twiceIn));
    test.ConnectKey(a, test.Key(twiceOut), b, test.Key(twiceIn));
    REQUIRE(test.outer.isReady && twice.isReady && shrink.isReady);

    REQUIRE(test.Plan(b));
    CHECK(test.problems.IsEmpty());
    REQUIRE(test.plan.Steps().Size() == 6);
    for (usize at = 2; at < 6; ++at) {
        const PlantNodeOrigins::Entry* const origin =
            test.resolved.Origins().Find(test.plan.Steps()[at].node);
        REQUIRE(origin != nullptr);
        CHECK(origin->rootNode == (at < 4 ? a : b) && origin->rootGraph == PlantMainGraphId);
        CHECK(origin->asset == GraphId(2) && origin->insideNode == scale);
    }

    // 그대로 펼쳐도 Guid가 겹치지 않고 늘 같다.
    const Guid last = test.plan.Steps()[5].node;
    REQUIRE(test.Plan(b));
    CHECK(test.plan.Steps()[5].node == last && test.plan.Steps()[4].node != last);
}

// 접은 노드 안의 Subgraph와, 안쪽 그래프에 있는 접은 노드다.
TEST(PlantSubgraph_WorksWithCollapsedNodes) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument folded(env);
    const Guid in = AddPin(env, folded, PlantGraphInputNodeType, "In", PlantPinType::Seeds);
    const Guid box = folded.Add(nodegraph::CollapsedNodeTypeName);
    const auto inner = folded.AddInside(box);
    const Guid seeds = folded.Add(PlantSeedGeneratorNode, inner.graph);
    folded.Connect(inner.entry, "Places", seeds, "Seeds", inner.graph);
    folded.Connect(seeds, "Out", inner.exit, "Plants", inner.graph);
    folded.Connect(in, "Out", box, "Places");
    const Guid out = AddPin(env, folded, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
    folded.Connect(box, "Plants", out, PlantGraphOutputPin);

    SubgraphTest test(env);
    test.Offer(2, folded.document);
    const Guid scatter = test.outer.Add(PlantPointScatterNode);
    const Guid outerBox = test.outer.Add(nodegraph::CollapsedNodeTypeName);
    const auto place = test.outer.AddInside(outerBox);
    const Guid node = test.AddSubgraph(test.outer, 2, folded.document, place.graph);
    test.ConnectKey(place.entry, env.Intern("Places"), node, test.Key(in), place.graph);
    test.ConnectKey(node, test.Key(out), place.exit, env.Intern("Plants"), place.graph);
    test.outer.Connect(scatter, "Out", outerBox, "Places");
    REQUIRE(test.outer.isReady && folded.isReady);

    REQUIRE(test.Plan(outerBox));
    REQUIRE(test.plan.Steps().Size() == 2);
    const PlantNodeOrigins::Entry* const origin =
        test.resolved.Origins().Find(test.plan.Steps()[1].node);
    REQUIRE(origin != nullptr);
    CHECK(origin->rootNode == node && origin->rootGraph == place.id);
    CHECK(origin->insideNode == seeds && origin->insideGraph == inner.id);
}

// 안쪽 그래프에 밖으로 낸 값과 노드에서 바꾼 값을 넣는다. 같은 그래프를 쓰는 다른 노드는 그대로다.
TEST(PlantSubgraph_UsesTheValuesOfTheNode) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    Array<PlantGraphParameter> parameters(env.allocator);
    PlantGraphParameter parameter(env.allocator);
    parameter.id = Guid{7, 7};
    parameter.number = 2.0;
    parameter.maximum = 4.0;
    PlantParameterTarget target(env.allocator);
    target.node = inside.scale;
    for (const FieldSchema& field : GeneratedType<PlantScaleSettings>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "scale") {
            PropertyBindingSegment segment;
            segment.field = field.id;
            REQUIRE(target.path.TryPushBack(segment));
        }
    }

    REQUIRE(target.path.Size() == 1);
    REQUIRE(parameter.targets.TryPushBack(Move(target)));
    REQUIRE(parameters.TryPushBack(Move(parameter)));

    SubgraphTest test(env);
    test.Offer(2, inside.graph.document, parameters.View());
    const Guid plain = test.AddFedSubgraph(inside, 2);
    const Guid changed = test.AddFedSubgraph(inside, 2);
    PlantSubgraphSettings settings(env.allocator);
    PlantGraphPins pins(env.allocator);
    REQUIRE(ListPlantGraphPins(env.nodes, env.objects, env.objects.OwnerAccess(),
                               inside.graph.document, pins));
    REQUIRE(settings.graph.TryAssign(GraphId(2), StringView()));
    settings.inputs = Move(pins.inputs);
    settings.outputs = Move(pins.outputs);
    PlantParameterOverride value(env.allocator);
    value.id = Guid{7, 7};
    const Guid changedId = value.id;
    // 범위로 잘린다.
    value.number = 9.0;
    REQUIRE(settings.overrides.TryPushBack(Move(value)));
    WriteSettings(env, test.outer, changed, settings);
    REQUIRE(test.outer.isReady);

    const auto scaleOf = [&]() noexcept {
        PlantScaleSettings read;
        for (const nodegraph::Graph& graph : test.resolved.Document().graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                auto lease = env.types.AcquireValueType(GeneratedType<PlantScaleSettings>::Id(),
                                                        TypeKind::Struct);
                if (node.id == test.plan.Steps()[2].node && lease) {
                    CHECK(LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                           node.properties.bytes.View(), lease.Value(), &read));
                }
            }
        }

        return read.scale;
    };
    REQUIRE(test.Plan(plain));
    CHECK(scaleOf() == 2.0f);
    REQUIRE(test.Plan(changed));
    CHECK(scaleOf() == 4.0f);
    REQUIRE(test.problems.Size() == 1);
    CHECK(test.problems[0].kind == PlantGraphProblemKind::ParameterOutOfRange);
    CHECK(test.problems[0].node == changed && test.problems[0].parameter == changedId);
}

// 혼자 볼 때만 Preview를 쓴다.
TEST(PlantSubgraph_UsesThePreviewAlone) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    const Guid scatter = inside.graph.Add(PlantPointScatterNode);
    inside.graph.Connect(scatter, "Out", inside.entry, PlantGraphInputPreviewPin);
    REQUIRE(inside.graph.isReady);

    SubgraphTest alone(env);
    REQUIRE(nodegraph::CloneGraphDocument(inside.graph.document, alone.outer.document));
    REQUIRE(alone.Plan(inside.exit));
    CHECK(alone.HasSteps(OneTreeSteps));
    REQUIRE(alone.Plan(inside.entry));
    CHECK(alone.plan.Steps().Size() == 1);

    SubgraphTest test(env);
    test.Offer(2, inside.graph.document);
    const Guid node = test.AddSubgraph(test.outer, 2, inside.graph.document);
    REQUIRE(test.outer.isReady);
    CHECK(test.FailsWith(node, PlantGraphProblemKind::MissingInput, node));
    REQUIRE(test.problems.Size() == 1);
    CHECK(test.problems[0].insideAsset == GraphId(2));
    CHECK(test.problems[0].insideNode == inside.seeds);
}

// 안쪽의 Export 노드는 내보내지 않는다.
TEST(PlantSubgraph_LeavesOutTheInsideExport) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    (void)inside.graph.Add(PlantExportNodeType);
    SubgraphTest test(env);
    test.Offer(2, inside.graph.document);
    (void)test.AddFedSubgraph(inside, 2);
    const Guid own = test.outer.Add(PlantExportNodeType);
    REQUIRE(test.outer.isReady && inside.graph.isReady);

    REQUIRE(test.Open());
    Array<PlantExportNode> exports(env.allocator);
    REQUIRE(ListPlantExports(env.nodes, env.objects, env.objects.OwnerAccess(),
                             test.resolved.Document(), exports));
    REQUIRE(exports.Size() == 1);
    CHECK(exports[0].node == own);
}

// 펼칠 수 없는 까닭은 그 노드를 계산할 때만 알린다.
TEST(PlantSubgraph_TellsWhyItCannotOpen) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    InsideGraph inside(env);
    SubgraphTest test(env);
    test.Offer(1, test.outer.document);
    test.Offer(2, inside.graph.document);
    const Guid empty = test.outer.Add(PlantSubgraphNodeType);
    const Guid missing = test.AddSubgraph(test.outer, 9, inside.graph.document);
    const Guid itself = test.AddSubgraph(test.outer, 1, inside.graph.document);
    const Guid good = test.AddFedSubgraph(inside, 2);
    REQUIRE(test.outer.isReady);

    CHECK(test.FailsWith(empty, PlantGraphProblemKind::BadSubgraph, empty));
    CHECK(test.FailsWith(missing, PlantGraphProblemKind::BadSubgraph, missing));
    CHECK(test.problems[0].error == ErrorCode::NotFound);
    CHECK(test.FailsWith(itself, PlantGraphProblemKind::SubgraphCycle, itself));
    REQUIRE(test.Plan(good));
    CHECK(test.problems.IsEmpty());

    // 핀이 늘었다.
    const Guid more =
        AddPin(env, inside.graph, PlantGraphInputNodeType, "More", PlantPinType::Seeds);
    CHECK(test.FailsWith(good, PlantGraphProblemKind::StaleSubgraph, good));
    REQUIRE(inside.graph.Main().nodes.Last().id == more);
    REQUIRE(inside.graph.Main().nodes.TryPopBack());
    REQUIRE(test.Plan(good));

    const auto box = inside.graph.AddInside(inside.graph.Add(nodegraph::CollapsedNodeTypeName));
    (void)AddPin(env, inside.graph, PlantGraphInputNodeType, "Deep", PlantPinType::Seeds, 0,
                 box.graph);
    CHECK(test.FailsWith(good, PlantGraphProblemKind::CollapsedGraphPin, good));
}

// 돌아서 자신을 쓰면 안쪽에서 막고, 보는 그래프의 노드로 알린다.
TEST(PlantSubgraph_FindsALoopThroughAnotherGraph) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SubgraphTest test(env);
    PlantTestDocument other(env);
    test.Offer(1, test.outer.document);
    test.Offer(2, other.document);
    const Guid out = AddPin(env, other, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
    const Guid outerOut =
        AddPin(env, test.outer, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
    const Guid back = test.AddSubgraph(other, 1, test.outer.document);
    nodegraph::GraphEdge edge;
    edge.fromNode = back;
    edge.fromPin = test.Key(outerOut);
    edge.toNode = out;
    edge.toPin = env.Intern(PlantGraphOutputPin);
    REQUIRE(other.Main().edges.TryPushBack(edge));
    const Guid node = test.AddSubgraph(test.outer, 2, other.document);
    REQUIRE(test.outer.isReady && other.isReady);

    CHECK(test.FailsWith(node, PlantGraphProblemKind::SubgraphCycle, node));
    REQUIRE(test.problems.Size() == 1);
    CHECK(test.problems[0].insideAsset == GraphId(2) && test.problems[0].insideNode == back);
}

// 깊이 겹친 것은 막는다. 한도까지는 펼친다.
TEST(PlantSubgraph_StopsAtTheDepthLimit) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    SubgraphTest test(env);
    // 안쪽부터 짓는다. 0번은 씨앗을 받아 그대로 내고, 그 밖은 앞의 것을 넣는다.
    constexpr usize Count = 17;
    Array<UniquePtr<PlantTestDocument>> chain(env.allocator);
    Array<Guid> entries(env.allocator);
    Array<Guid> exits(env.allocator);
    for (usize at = 0; at < Count; ++at) {
        auto made = UniquePtr<PlantTestDocument>::TryMake(env.allocator, env);
        REQUIRE(made);
        PlantTestDocument& graph = *made.Value();
        const Guid entry =
            AddPin(env, graph, PlantGraphInputNodeType, "In", PlantPinType::Skeleton);
        const Guid exit =
            AddPin(env, graph, PlantGraphOutputNodeType, "Out", PlantPinType::Skeleton);
        if (at == 0) {
            graph.Connect(graph.AddAfter(entry, "Plant.Scale"), "Out", exit, PlantGraphOutputPin);
        } else {
            const Guid node = test.AddSubgraph(graph, 100 + at - 1, chain[at - 1]->document);
            nodegraph::GraphEdge edge;
            edge.fromNode = entry;
            edge.fromPin = env.Intern("Out");
            edge.toNode = node;
            edge.toPin = test.Key(entries[at - 1]);
            REQUIRE(graph.Main().edges.TryPushBack(edge));
            edge.fromNode = node;
            edge.fromPin = test.Key(exits[at - 1]);
            edge.toNode = exit;
            edge.toPin = env.Intern(PlantGraphOutputPin);
            REQUIRE(graph.Main().edges.TryPushBack(edge));
        }

        REQUIRE(graph.isReady && entries.TryPushBack(entry) && exits.TryPushBack(exit) &&
                chain.TryPushBack(Move(made.Value())));
        test.Offer(100 + at, chain[at]->document);
    }

    const Guid scatter = test.outer.Add(PlantPointScatterNode);
    const Guid seeds = test.outer.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds");
    const Guid allowed = test.AddSubgraph(test.outer, 100 + Count - 2, chain[Count - 2]->document);
    test.ConnectKey(seeds, env.Intern("Out"), allowed, test.Key(entries[Count - 2]));
    const Guid refused = test.AddSubgraph(test.outer, 100 + Count - 1, chain[Count - 1]->document);
    test.ConnectKey(seeds, env.Intern("Out"), refused, test.Key(entries[Count - 1]));
    REQUIRE(test.outer.isReady);
    REQUIRE(test.Plan(allowed));
    CHECK(test.plan.Steps().Size() == 3);
    CHECK(test.FailsWith(refused, PlantGraphProblemKind::SubgraphTooDeep, refused));
}

} // namespace rocks::test::plant_subgraph_file
