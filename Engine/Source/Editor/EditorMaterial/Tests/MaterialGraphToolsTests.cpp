#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/GraphTools/MaterialGraphTools.h"
#include "../Private/GraphTools/MaterialUnusedNodes.h"
#include "../Private/Preview/MaterialEditorPreferences.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorMaterial/MaterialEditorSettings.generated.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphMutatorModel.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.generated.h>
#include <MaterialSchema/Nodes/Utility/NamedRerouteUsageProperties.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 그래프 정리 도구의 시험이다(Docs/Design/MaterialEditor 13.3절 MED62–MED64): 쓰이지 않는
// 노드 찾기, 맞지 않는 샘플러 고치기, 핀 숨기기와 흐리게 하기의 저장.
#if ROCKS_WITH_EDITOR_DATA

namespace material_graph_tools_tests_file {

using namespace material_node_assets_test;
using editor::BuildMaterialCleanUp;
using editor::GraphCanvas;
using editor::GraphMutatorModel;
using editor::GraphViewModel;
using editor::HasMaterialGraphResult;
using editor::MaterialEditorPreferences;
using editor::MaterialGraphTools;

namespace {

constexpr StringView ColorType = "Material.Constant3";
constexpr StringView SumType = "Material.Add";
constexpr StringView TangentType = "Material.TangentOutput";
constexpr StringView DeclarationType = "Material.NamedRerouteDeclaration";
constexpr StringView UsageType = "Material.NamedRerouteUsage";
constexpr StringView SampleType = "Material.TextureSample";
constexpr StringView ObjectType = "Material.TextureObject";
constexpr StringView AbsentType = "Material.NoSuchNode";
constexpr StringView TextureField = "texture";

constexpr Guid ToolNode(uint64 id) noexcept {
    return Guid{0x4754, id};
}

constexpr Guid InnerGraph{0x4755, 1};
constexpr Guid SecondInnerGraph{0x4755, 2};
constexpr Guid ThirdInnerGraph{0x4755, 3};

// 문서를 바로 채운 뒤 모델로 연다. 그래프 0이 주 그래프다.
struct GraphToolsBench {
    GraphToolsBench() noexcept : document(nodes.env.allocator), layout(nodes.env.allocator) {
        document.domain = nodes.Intern(rocks::material::MaterialDomainName);
        document.mainGraph = NodeAssetsGraph;
        ok = nodes.ok && AddGraph(NodeAssetsGraph, GraphRole::Main, Guid{});
    }

    bool AddGraph(Guid id, GraphRole role, Guid owner) noexcept {
        Graph graph(nodes.env.allocator);
        graph.id = id;
        graph.role = role;
        graph.ownerNode = owner;
        GraphLayout place(nodes.env.allocator);
        place.graph = id;
        return document.graphs.TryPushBack(Move(graph)) && layout.graphs.TryPushBack(Move(place));
    }

    bool Add(usize graph, Guid id, Name type, Span<const uint8> properties) noexcept {
        GraphNode node(nodes.env.allocator);
        node.id = id;
        node.type = type;
        node.typeSchemaVersion = 1;
        NodeLayout place(nodes.env.allocator);
        place.node = id;
        return node.properties.bytes.TryAppend(properties) &&
               document.graphs[graph].nodes.TryPushBack(Move(node)) &&
               layout.graphs[graph].nodes.TryPushBack(Move(place));
    }

    // 속성이 기본값인 노드를 더한다.
    bool Add(usize graph, Guid id, StringView type) noexcept {
        const Name name = nodes.Intern(type);
        const bool isMaterial = nodes.catalog.Catalog().Find(name) != nullptr;
        const Array<uint8> properties =
            isMaterial ? nodes.Record(type) : Array<uint8>(nodes.env.allocator);
        return Add(graph, id, name, properties.View());
    }

    // 접은 노드 owner와 그 안의 경계 노드 둘(입력 In, 출력 Out)을 더한다.
    bool AddCollapsed(Guid graphId, Guid owner, Guid input, Guid output) noexcept {
        const NodeTypeRegistry& registry = nodes.catalog.Registry();
        GraphBoundaryPin in;
        in.key = nodes.Intern("In");
        in.type = nodes.Intern("Float3");
        GraphBoundaryPin out = in;
        out.key = nodes.Intern("Out");
        const usize graph = document.graphs.Size();
        return Add(0, owner, registry.CollapsedType(), {}) &&
               AddGraph(graphId, GraphRole::Collapsed, owner) &&
               document.graphs[graph].inputs.TryPushBack(in) &&
               document.graphs[graph].outputs.TryPushBack(out) &&
               Add(graph, input, registry.GraphInputType(), {}) &&
               Add(graph, output, registry.GraphOutputType(), {});
    }

    bool AddUsage(usize graph, Guid id, Guid declaration) noexcept {
        NodePropertyWriter writer(
            nodes.env.allocator,
            GeneratedType<rocks::material::NamedRerouteUsageProperties>::Schema());
        auto bytes = writer.WriteGuid("declaration", declaration)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && Add(graph, id, nodes.Intern(UsageType), bytes.Value().View());
    }

    bool Wire(usize graph, Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        return document.graphs[graph]
            .edges
            .TryPushBack(
                NodeAssetsBench::Edge(from, nodes.Intern(fromPin), to, nodes.Intern(toPin)))
            .IsOk();
    }

    bool Open() noexcept {
        Allocator& allocator = nodes.env.allocator;
        if (!CanonicalizeGraphDocument(document, &layout, nodes.env.names, allocator)) {
            return false;
        }

        auto made = GraphMutatorModel::TryMake(allocator, document, layout,
                                               nodes.catalog.MutableRegistry(), nodes.ids);
        CHECK(made);
        if (!made) {
            return false;
        }

        model = Move(made.Value());
        return true;
    }

    // 쓰이지 않는 노드를 지우고 그 수를 준다(실패는 IndexNone).
    usize CleanUp() noexcept {
        GraphCommandList list(nodes.env.allocator);
        usize count = IndexNone;
        {
            auto read = model->Read();
            const Result<usize> removed =
                read ? BuildMaterialCleanUp(read.Value().View(), nodes.catalog.Catalog(),
                                            nodes.env.allocator, list)
                     : Result<usize>::Failure(read.Error());
            count = removed ? removed.Value() : IndexNone;
        }

        const bool runs = count != 0 && count != IndexNone;
        return !runs || model->Execute(list, Text(Invariant("Clean"))).IsSuccess() ? count
                                                                                   : IndexNone;
    }

    bool Has(Guid id) const noexcept {
        for (const Graph& graph : document.graphs) {
            for (const GraphNode& node : graph.nodes) {
                if (node.id == id) {
                    return true;
                }
            }
        }

        return false;
    }

    usize Count() const noexcept {
        usize count = 0;
        for (const Graph& graph : document.graphs) {
            count += graph.nodes.Size();
        }

        return count;
    }

    Span<const uint8> Stored(Guid id) const noexcept {
        for (const GraphNode& node : document.graphs[0].nodes) {
            if (node.id == id) {
                return node.properties.bytes.View();
            }
        }

        return {};
    }

    // Mask 텍스처에 맞춘 뒤 텍스처만 바꾼 TextureSample이다(샘플러 종류는 Masks로 남는다).
    bool AddMismatched(Guid id, uint64 texture) noexcept {
        const Array<uint8> masks = nodes.Filled(SampleType, {FixedId(MaskTextureId), AssetId{}});
        Array<uint8> changed(nodes.env.allocator);
        return nodes.WithReference(nodes.Intern(SampleType), masks.View(), TextureField,
                                   FixedId(texture), changed) &&
               Add(0, id, nodes.Intern(SampleType), changed.View());
    }

    NodeAssetsBench nodes;
    GraphDocument document;
    GraphDocumentLayout layout;
    SharedPtr<GraphMutatorModel> model;
    bool ok = false;
};

// 도구까지 갖춘 시험대다.
struct StartedTools {
    explicit StartedTools(GraphToolsBench& bench) noexcept : tools(bench.nodes.env.allocator) {
        Allocator& allocator = bench.nodes.env.allocator;
        auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return;
        }

        auto made = SharedPtr<GraphCanvas>::TryMake(allocator, allocator,
                                                    SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || !made.Value()->SetModel(bench.model)) {
            return;
        }

        canvas = Move(made.Value());
        ok = tools.Start(MakeArgs(bench, SharedPtr<ui::TextShaper>(shaper.Value()))).IsOk();
    }

    ~StartedTools() {
        tools.Stop();
        if (canvas) {
            (void)canvas->SetModel({});
        }
    }

    MaterialGraphTools::Args MakeArgs(GraphToolsBench& bench,
                                      SharedPtr<ui::TextShaper> shaper) noexcept {
        return {.canvas = canvas,
                .assets = bench.nodes.assets.Get(),
                .catalog = &bench.nodes.catalog.Catalog(),
                .preferences = &preferences,
                .shaper = Move(shaper),
                .outputType = bench.nodes.Intern(rocks::material::MaterialOutputNodeTypeName)};
    }

    MaterialEditorPreferences preferences;
    SharedPtr<GraphCanvas> canvas;
    MaterialGraphTools tools;
    bool ok = false;
};

} // namespace

// 결과와 custom 출력에 닿는 노드는 남고, 나머지는 서로 이어져 있어도 지운다. 종류를 모르는 노드는
// 결과인지 알 수 없으므로 그 입력까지 남긴다.
TEST(MaterialUnusedNodes_KeepsWhatTheResultUses) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid output = ToolNode(1);
    const Guid color = ToolNode(2);
    const Guid tangent = ToolNode(3);
    const Guid direction = ToolNode(4);
    const Guid unknown = ToolNode(5);
    const Guid unknownInput = ToolNode(6);
    const Guid sum = ToolNode(7);
    const Guid sumInput = ToolNode(8);
    REQUIRE(bench.Add(0, output, rocks::material::MaterialOutputNodeTypeName) &&
            bench.Add(0, color, ColorType) && bench.Add(0, tangent, TangentType) &&
            bench.Add(0, direction, ColorType) && bench.Add(0, unknown, AbsentType) &&
            bench.Add(0, unknownInput, ColorType) && bench.Add(0, sum, SumType) &&
            bench.Add(0, sumInput, ColorType));
    REQUIRE(bench.Wire(0, color, "Result", output, "EmissiveColor") &&
            bench.Wire(0, direction, "Result", tangent, "Input") &&
            bench.Wire(0, unknownInput, "Result", unknown, "In") &&
            // 쓰이는 노드의 출력이 쓰이지 않는 노드로도 간다.
            bench.Wire(0, color, "Result", sum, "A") &&
            bench.Wire(0, sumInput, "Result", sum, "B"));
    REQUIRE(bench.Open());
    CHECK(bench.CleanUp() == 2);
    CHECK(!bench.Has(sum) && !bench.Has(sumInput));
    for (const Guid kept : {output, color, tangent, direction, unknown, unknownInput}) {
        CHECK(bench.Has(kept));
    }

    // 더 지울 것이 없다.
    CHECK(bench.CleanUp() == 0);
}

// 이름 있는 재경유의 사용 노드는 그 선언을 쓴다. 쓰이지 않는 사용 노드는 선언을 붙잡지 않는다.
TEST(MaterialUnusedNodes_FollowsNamedReroutes) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid output = ToolNode(1);
    const Guid usage = ToolNode(2);
    const Guid declaration = ToolNode(3);
    const Guid color = ToolNode(4);
    const Guid lostUsage = ToolNode(5);
    const Guid lostDeclaration = ToolNode(6);
    const Guid lostColor = ToolNode(7);
    REQUIRE(bench.Add(0, output, rocks::material::MaterialOutputNodeTypeName) &&
            bench.AddUsage(0, usage, declaration) && bench.Add(0, declaration, DeclarationType) &&
            bench.Add(0, color, ColorType) && bench.AddUsage(0, lostUsage, lostDeclaration) &&
            bench.Add(0, lostDeclaration, DeclarationType) && bench.Add(0, lostColor, ColorType));
    REQUIRE(bench.Wire(0, usage, "Result", output, "EmissiveColor") &&
            bench.Wire(0, color, "Result", declaration, "Input") &&
            bench.Wire(0, lostColor, "Result", lostDeclaration, "Input"));
    REQUIRE(bench.Open());
    CHECK(bench.CleanUp() == 3);
    CHECK(bench.Has(usage) && bench.Has(declaration) && bench.Has(color));
    CHECK(!bench.Has(lostUsage) && !bench.Has(lostDeclaration) && !bench.Has(lostColor));
}

// 접은 노드는 안팎이 이어진다. 쓰이지 않는 접은 노드는 안까지 지우되 하나로 세고, 안에 custom
// 출력이 있으면 남긴다. 경계 노드는 지우지 않는다.
TEST(MaterialUnusedNodes_WalksThroughCollapsedNodes) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid output = ToolNode(1);
    const Guid color = ToolNode(2);
    const Guid used = ToolNode(3);
    const Guid lost = ToolNode(4);
    const Guid holder = ToolNode(5);
    const Guid holderColor = ToolNode(6);
    REQUIRE(bench.Add(0, output, rocks::material::MaterialOutputNodeTypeName) &&
            bench.Add(0, color, ColorType) && bench.Add(0, holderColor, ColorType) &&
            bench.AddCollapsed(InnerGraph, used, ToolNode(10), ToolNode(11)) &&
            bench.AddCollapsed(SecondInnerGraph, lost, ToolNode(20), ToolNode(21)) &&
            bench.AddCollapsed(ThirdInnerGraph, holder, ToolNode(30), ToolNode(31)));
    const Guid innerSum = ToolNode(12);
    const Guid innerLost = ToolNode(13);
    const Guid lostInner = ToolNode(22);
    const Guid tangent = ToolNode(32);
    const Guid tangentColor = ToolNode(33);
    REQUIRE(bench.Add(1, innerSum, SumType) && bench.Add(1, innerLost, ColorType) &&
            bench.Add(2, lostInner, ColorType) && bench.Add(3, tangent, TangentType) &&
            bench.Add(3, tangentColor, ColorType));
    REQUIRE(bench.Wire(0, color, "Result", used, "In") &&
            bench.Wire(0, used, "Out", output, "EmissiveColor") &&
            // 남기기만 하는 접은 노드의 입력은 쓰이지 않는다.
            bench.Wire(0, holderColor, "Result", holder, "In") &&
            bench.Wire(1, ToolNode(10), "In", innerSum, "A") &&
            bench.Wire(1, innerSum, "Result", ToolNode(11), "Out") &&
            bench.Wire(2, lostInner, "Result", ToolNode(21), "Out") &&
            bench.Wire(3, tangentColor, "Result", tangent, "Input"));
    REQUIRE(bench.Open());
    CHECK(bench.CleanUp() == 3);
    CHECK(!bench.Has(innerLost) && !bench.Has(lost) && !bench.Has(lostInner) &&
          !bench.Has(holderColor));
    CHECK(bench.document.graphs.Size() == 3);
    for (const Guid kept : {output, color, used, innerSum, holder, tangent, tangentColor,
                            ToolNode(10), ToolNode(11), ToolNode(30), ToolNode(31)}) {
        CHECK(bench.Has(kept));
    }
}

// 결과 노드가 없으면 무엇이 쓰이는지 알 수 없으므로 지우지 않는다. 함수에서는 Function Output,
// 레이어 함수에서는 Layer Output이 결과다.
TEST(MaterialUnusedNodes_NeedsAResult) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add(0, ToolNode(1), ColorType) && bench.Add(0, ToolNode(2), TangentType));
    REQUIRE(bench.Open());
    CHECK(!HasMaterialGraphResult(bench.model->Read().Value().View()));
    CHECK(bench.CleanUp() == 0 && bench.Count() == 2);

    const StringView results[] = {rocks::material::MaterialFunctionOutputNodeTypeName,
                                  rocks::material::MaterialLayerOutputNodeTypeName};
    for (const StringView result : results) {
        GraphToolsBench function;
        REQUIRE(function.ok);
        REQUIRE(function.Add(0, ToolNode(1), result) && function.Add(0, ToolNode(2), ColorType) &&
                function.Add(0, ToolNode(3), ColorType) &&
                function.Wire(0, ToolNode(2), "Result", ToolNode(1), "A"));
        REQUIRE(function.Open());
        CHECK(HasMaterialGraphResult(function.model->Read().Value().View()));
        CHECK(function.CleanUp() == 1 && !function.Has(ToolNode(3)));
    }
}

// 텍스처와 샘플러 종류가 다른 노드만 고친다. 텍스처를 핀으로 받는 노드, 텍스처가 없는 노드, 읽을 수
// 없는 텍스처는 건너뛴다. 나머지 속성은 그대로다.
TEST(MaterialNodeAssets_CollectsSamplerFixes) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid right = ToolNode(1);
    const Guid wrong = ToolNode(2);
    const Guid wired = ToolNode(3);
    const Guid object = ToolNode(4);
    const Guid empty = ToolNode(5);
    const Guid absent = ToolNode(6);
    const Array<uint8> normal =
        bench.nodes.Filled(SampleType, {FixedId(NormalTextureId), AssetId{}});
    const Array<uint8> source =
        bench.nodes.Filled(ObjectType, {FixedId(NormalTextureId), AssetId{}});
    REQUIRE(bench.Add(0, right, bench.nodes.Intern(SampleType), normal.View()) &&
            bench.AddMismatched(wrong, NormalTextureId) &&
            bench.AddMismatched(wired, NormalTextureId) &&
            bench.Add(0, object, bench.nodes.Intern(ObjectType), source.View()) &&
            bench.Add(0, empty, SampleType) && bench.AddMismatched(absent, AbsentAssetId) &&
            bench.Wire(0, object, "Result", wired, "TextureObject"));
    REQUIRE(bench.Open());
    Array<MaterialNodeAssets::SamplerFix> fixes(bench.nodes.env.allocator);
    auto read = bench.model->Read();
    REQUIRE(read && bench.nodes.assets->CollectSamplerFixes(read.Value().View(), fixes));
    REQUIRE(fixes.Size() == 1);
    CHECK(fixes[0].graph == NodeAssetsGraph && fixes[0].node == wrong);
    const NodeAssetsBench::Seen before =
        bench.nodes.Look(SampleType, TextureField, bench.Stored(wrong));
    const NodeAssetsBench::Seen after =
        bench.nodes.Look(SampleType, TextureField, fixes[0].properties.View());
    CHECK(before.sampler == static_cast<int64>(SamplerType::Masks));
    CHECK(after.sampler == static_cast<int64>(SamplerType::Normal));
    CHECK(after.asset == FixedId(NormalTextureId));
}

// Clean Up은 undo 하나다. 멈추거나 모델을 떼면 할 수 없다.
TEST(MaterialGraphTools_CleansUp) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add(0, ToolNode(1), rocks::material::MaterialOutputNodeTypeName) &&
            bench.Add(0, ToolNode(2), ColorType) && bench.Add(0, ToolNode(3), SumType) &&
            bench.Open());
    StartedTools started(bench);
    REQUIRE(started.ok);
    MaterialGraphTools& tools = started.tools;
    REQUIRE(tools.CanCleanUp());
    const Guid chosen[] = {ToolNode(2)};
    started.canvas->SetSelection(chosen);
    tools.CleanUp();
    CHECK(bench.Count() == 1 && started.canvas->Selection().Count() == 0);
    CHECK(started.canvas->UndoEdit() && bench.Count() == 3);
    CHECK(!started.canvas->CanUndoEdit());

    tools.Stop();
    CHECK(!tools.IsStarted() && !tools.CanCleanUp() && !tools.CanFixSamplers());
    tools.CleanUp();
    tools.FixSamplers();
    tools.Update();
    CHECK(bench.Count() == 3);
}

// 고칠 수를 물어보고, 그렇다고 답해야 고친다(undo 하나). 고칠 것이 없으면 묻지 않는다.
TEST(MaterialGraphTools_AsksBeforeFixingSamplers) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddMismatched(ToolNode(1), NormalTextureId) &&
            bench.AddMismatched(ToolNode(2), NormalTextureId) && bench.Open());
    StartedTools started(bench);
    REQUIRE(started.ok);
    usize asked = 0;
    usize told = 0;
    bool answer = false;
    started.tools.SetQuestionHook(
        MaterialGraphTools::QuestionHook::CreateLambda([&](usize count) noexcept {
            ++asked;
            told = count;
            return answer;
        }));
    const auto samplerOf = [&](Guid node) noexcept {
        return bench.nodes.Look(SampleType, TextureField, bench.Stored(node)).sampler;
    };
    constexpr int64 Masks = static_cast<int64>(SamplerType::Masks);
    constexpr int64 Normal = static_cast<int64>(SamplerType::Normal);
    REQUIRE(started.tools.CanFixSamplers());
    started.tools.FixSamplers();
    CHECK(asked == 1 && told == 2 && samplerOf(ToolNode(1)) == Masks);

    answer = true;
    started.tools.FixSamplers();
    CHECK(asked == 2 && samplerOf(ToolNode(1)) == Normal && samplerOf(ToolNode(2)) == Normal);
    started.tools.FixSamplers();
    CHECK(asked == 2);
    CHECK(started.canvas->UndoEdit());
    CHECK(samplerOf(ToolNode(1)) == Masks && samplerOf(ToolNode(2)) == Masks);
}

// 핀 숨기기와 흐리게 하기는 설정에 남아 다음에 시작하는 도구의 처음 값이 된다. 나머지 옵션은 남지
// 않는다.
TEST(MaterialGraphTools_RemembersTheToggles) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Add(0, ToolNode(1), ColorType) && bench.Open());
    StartedTools started(bench);
    REQUIRE(started.ok);
    MaterialGraphTools& tools = started.tools;
    CHECK(!tools.HidesUnconnectedPins() && !tools.Unrelated().IsHiding());
    tools.SetHidesUnconnectedPins(true);
    tools.SetHidesUnrelated(true);
    tools.Unrelated().SetFocusesChain(true);
    CHECK(started.preferences.Values().hideUnconnectedPins &&
          started.preferences.Values().hideUnrelatedNodes);
    CHECK(tools.Start(started.MakeArgs(bench, {})).Error() == ErrorCode::AlreadyExists);

    MaterialGraphTools next(bench.nodes.env.allocator);
    MaterialGraphTools::Args missing = started.MakeArgs(bench, {});
    missing.catalog = nullptr;
    CHECK(next.Start(Move(missing)).Error() == ErrorCode::InvalidArgument);
    REQUIRE(next.Start(started.MakeArgs(bench, {})));
    CHECK(next.HidesUnconnectedPins() && next.Unrelated().IsHiding() &&
          !next.Unrelated().FocusesChain());
    next.Stop();
}

} // namespace material_graph_tools_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
