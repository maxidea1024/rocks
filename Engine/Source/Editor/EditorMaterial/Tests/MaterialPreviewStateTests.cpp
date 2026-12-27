#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/GraphTools/MaterialPreviewState.h"
#include "../Private/GraphTools/MaterialUnusedNodes.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <GraphView/GraphCanvas.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <TestSupport/Test.h>

// Preview State의 시험이다(Docs/Design/MaterialEditor 14.3절 MED87–MED89): 품질과 기능 등급의
// 스위치, 정적 스위치의 값, 켜지는 때, 접은 노드, 그래프를 따라가는 상태.
#if ROCKS_WITH_EDITOR_DATA

namespace material_preview_state_tests_file {

using namespace material_graph_tools_test;
using editor::CollectUnusedMaterialNodes;
using editor::GraphCanvas;
using editor::MaterialGraphChoice;
using editor::MaterialPreviewState;
using editor::MaterialPreviewTier;
using rocks::material::MaterialQualityLevel;

namespace {

constexpr StringView QualityType = "Material.QualitySwitch";
constexpr StringView TierType = "Material.CapabilityTierSwitch";
constexpr StringView SwitchType = "Material.StaticSwitch";
constexpr StringView SwitchParameterType = "Material.StaticSwitchParameter";
constexpr StringView BoolType = "Material.StaticBool";
constexpr StringView BoolParameterType = "Material.StaticBoolParameter";
constexpr StringView ScalarType = "Material.Constant";
constexpr StringView EmissivePin = "EmissiveColor";

constexpr Guid ResultNode = ToolNode(1);
constexpr Guid SwitchNode = ToolNode(2);
constexpr Guid FirstNode = ToolNode(3);
constexpr Guid SecondNode = ToolNode(4);
constexpr Guid ThirdNode = ToolNode(5);
constexpr Guid LooseNode = ToolNode(6);
constexpr Guid ValueNode = ToolNode(7);
constexpr Guid PassNode = ToolNode(8);
constexpr Guid DeclareNode = ToolNode(9);

struct StateBench : GraphToolsBench {
    // 결과에 이어진 스위치와 어디에도 이어지지 않은 노드 하나다.
    explicit StateBench(StringView type, bool value = false) noexcept {
        ok = ok && Add(0, ResultNode, rocks::material::MaterialOutputNodeTypeName) &&
             AddBool(SwitchNode, type, "defaultValue", value) &&
             Wire(0, SwitchNode, "Result", ResultNode, EmissivePin) &&
             Add(0, LooseNode, ScalarType);
    }

    // bool 필드가 value인 노드다. 필드가 없는 종류면 기본 속성이다.
    bool AddBool(Guid id, StringView type, StringView field, bool value) noexcept {
        const rocks::material::MaterialNodeDefinition* definition =
            nodes.catalog.Catalog().Find(nodes.Intern(type));
        if (definition == nullptr) {
            return false;
        }

        if (definition->propertiesSchema == nullptr) {
            return Add(0, id, type);
        }

        NodePropertyWriter writer(nodes.env.allocator, definition->propertiesSchema());
        auto bytes = writer.WriteBool(field, value)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && Add(0, id, nodes.Intern(type), bytes.Value().View());
    }

    // 상수를 만들어 스위치의 pin에 잇는다.
    bool Feed(Guid id, StringView pin) noexcept {
        return Add(0, id, ScalarType) && Wire(0, id, "Result", SwitchNode, pin);
    }

    // 조건에서 쓰이지 않는 노드가 expected와 같은지다.
    bool Unused(const MaterialGraphChoice& choice, std::initializer_list<Guid> expected) noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        Array<Guid> found(nodes.env.allocator);
        if (!CollectUnusedMaterialNodes(read.Value().View(), nodes.catalog, choice,
                                        nodes.env.allocator, found) ||
            found.Size() != expected.size()) {
            return false;
        }

        for (const Guid& id : expected) {
            if (!found.Contains(id)) {
                return false;
            }
        }

        return true;
    }
};

constexpr MaterialGraphChoice Quality(MaterialQualityLevel quality) noexcept {
    return {.quality = quality};
}

constexpr MaterialGraphChoice Tier(MaterialPreviewTier tier) noexcept {
    return {.tier = tier};
}

constexpr MaterialGraphChoice FollowSwitches{.followsStaticSwitches = true};

} // namespace

// 고른 품질의 입력만 따라간다. 연결이 없으면 Default다.
TEST(MaterialPreviewState_FollowsTheQuality) {
    StateBench bench(QualityType);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "Default") && bench.Feed(SecondNode, "Low") &&
            bench.Feed(ThirdNode, "Epic") && bench.Open());
    CHECK(bench.Unused({}, {}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Low), {FirstNode, ThirdNode, LooseNode}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Epic), {FirstNode, SecondNode, LooseNode}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::High), {SecondNode, ThirdNode, LooseNode}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Medium), {SecondNode, ThirdNode, LooseNode}));
    // 기능 등급은 품질 스위치를 가르지 않는다.
    CHECK(bench.Unused(Tier(MaterialPreviewTier::Sm6), {LooseNode}));
}

TEST(MaterialPreviewState_FollowsTheTier) {
    StateBench bench(TierType);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "Default") && bench.Feed(SecondNode, "ES3_1") &&
            bench.Feed(ThirdNode, "SM6") && bench.Open());
    CHECK(bench.Unused(Tier(MaterialPreviewTier::Mobile), {FirstNode, ThirdNode, LooseNode}));
    CHECK(bench.Unused(Tier(MaterialPreviewTier::Sm5), {SecondNode, ThirdNode, LooseNode}));
    CHECK(bench.Unused(Tier(MaterialPreviewTier::Sm6), {FirstNode, SecondNode, LooseNode}));
}

// 두 쪽이 함께 쓰는 노드는 어느 쪽을 골라도 쓰인다.
TEST(MaterialPreviewState_KeepsSharedNodes) {
    StateBench bench(QualityType);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "Default") &&
            bench.Wire(0, FirstNode, "Result", SwitchNode, "Low") && bench.Open());
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Low), {LooseNode}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Epic), {LooseNode}));
}

TEST(MaterialPreviewState_FollowsSwitchParameters) {
    for (const bool value : {true, false}) {
        StateBench bench(SwitchParameterType, value);
        REQUIRE(bench.ok && bench.Feed(FirstNode, "A") && bench.Feed(SecondNode, "B") &&
                bench.Open());
        CHECK(bench.Unused(FollowSwitches, {value ? SecondNode : FirstNode, LooseNode}));
        CHECK(bench.Unused(Quality(MaterialQualityLevel::Low), {LooseNode}));
    }
}

// Static Switch는 정해지는 값만 따라간다. 값을 주는 노드는 쓰이는 노드다.
TEST(MaterialPreviewState_FollowsStaticSwitches) {
    for (const bool value : {true, false}) {
        const Guid lost = value ? SecondNode : FirstNode;
        {
            // 연결이 없으면 노드의 값이다.
            StateBench bench(SwitchType, value);
            REQUIRE(bench.ok && bench.Feed(FirstNode, "A") && bench.Feed(SecondNode, "B") &&
                    bench.Open());
            CHECK(bench.Unused(FollowSwitches, {lost, LooseNode}));
        }

        {
            // 이은 값이 노드의 값보다 먼저다.
            StateBench bench(SwitchType, !value);
            REQUIRE(bench.ok && bench.Feed(FirstNode, "A") && bench.Feed(SecondNode, "B") &&
                    bench.AddBool(ValueNode, BoolType, "value", value) &&
                    bench.Wire(0, ValueNode, "Result", SwitchNode, "Value") && bench.Open());
            CHECK(bench.Unused(FollowSwitches, {lost, LooseNode}));
        }

        {
            // 재경유와 이름 있는 재경유를 거슬러 간다.
            StateBench bench(SwitchType, !value);
            REQUIRE(bench.ok && bench.Feed(FirstNode, "A") && bench.Feed(SecondNode, "B") &&
                    bench.AddBool(ValueNode, BoolParameterType, "defaultValue", value) &&
                    bench.Add(0, DeclareNode, DeclarationType) &&
                    bench.AddUsage(0, PassNode, DeclareNode) &&
                    bench.Add(0, ThirdNode, bench.nodes.catalog.Registry().RerouteType(), {}) &&
                    bench.Wire(0, ValueNode, "Result", DeclareNode, "Input") &&
                    bench.Wire(0, PassNode, "Result", ThirdNode, "In") &&
                    bench.Wire(0, ThirdNode, "Out", SwitchNode, "Value") && bench.Open());
            CHECK(bench.Unused(FollowSwitches, {lost, LooseNode}));
        }
    }

    // 값이 정해지지 않으면 두 쪽을 모두 따라간다.
    StateBench bench(SwitchType, true);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "A") && bench.Feed(SecondNode, "B") &&
            bench.Feed(ValueNode, "Value") && bench.Open());
    CHECK(bench.Unused(FollowSwitches, {LooseNode}));
}

// 고르는 쪽이 없거나 결과 노드가 없으면 모두 보통이다.
TEST(MaterialPreviewState_NeedsAChoice) {
    StateBench bench(QualityType);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "Default") && bench.Open());
    CHECK(bench.Unused({}, {}));
    CHECK(bench.Unused(FollowSwitches, {}));

    GraphToolsBench empty;
    REQUIRE(empty.ok && empty.Add(0, FirstNode, ScalarType) && empty.Open());
    auto read = empty.model->Read();
    REQUIRE(read);
    Array<Guid> found(empty.nodes.env.allocator);
    REQUIRE(CollectUnusedMaterialNodes(read.Value().View(), empty.nodes.catalog,
                                       Quality(MaterialQualityLevel::Low),
                                       empty.nodes.env.allocator, found));
    CHECK(found.IsEmpty());
}

// 고르지 않은 쪽의 접은 노드는 안까지 쓰이지 않는다.
TEST(MaterialPreviewState_WalksThroughCollapsedNodes) {
    StateBench bench(QualityType);
    const Guid holder = ToolNode(20);
    const Guid inside = ToolNode(21);
    const Guid input = ToolNode(22);
    const Guid output = ToolNode(23);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "Default") &&
            bench.AddCollapsed(InnerGraph, holder, input, output) &&
            bench.Add(1, inside, ColorType) && bench.Wire(1, inside, "Result", output, "Out") &&
            bench.Wire(0, holder, "Out", SwitchNode, "Low") && bench.Open());
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Epic),
                       {holder, inside, input, output, LooseNode}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Low), {FirstNode, input, LooseNode}));
}

// 접은 노드 안의 스위치에서 고르지 않은 쪽은 바깥 입력까지 흐려진다. 접은 노드는 핀마다 가린다.
TEST(MaterialPreviewState_FollowsPinsOfCollapsedNodes) {
    StateBench bench(QualityType);
    const Guid holder = ToolNode(20);
    const Guid inside = ToolNode(21);
    const Guid input = ToolNode(22);
    const Guid output = ToolNode(23);
    REQUIRE(bench.ok && bench.AddCollapsed(InnerGraph, holder, input, output));
    GraphBoundaryPin second;
    second.key = bench.nodes.Intern("Second");
    second.type = bench.nodes.Intern("Float3");
    // 경계 핀의 이름은 입력과 출력을 통틀어 하나뿐이어야 한다.
    GraphBoundaryPin straight = second;
    straight.key = bench.nodes.Intern("Straight");
    REQUIRE(bench.document.graphs[1].inputs.TryPushBack(second) &&
            bench.document.graphs[1].outputs.TryPushBack(straight));
    // 안의 스위치는 In과 Second 가운데 하나를 Out으로 내고, 출력 Straight는 입력 Second 그대로다.
    REQUIRE(bench.Add(1, inside, QualityType) && bench.Wire(1, input, "In", inside, "Default") &&
            bench.Wire(1, input, "Second", inside, "Low") &&
            bench.Wire(1, inside, "Result", output, "Out") &&
            bench.Wire(1, input, "Second", output, "Straight"));
    REQUIRE(bench.Add(0, FirstNode, ScalarType) && bench.Add(0, SecondNode, ScalarType) &&
            bench.Wire(0, FirstNode, "Result", holder, "In") &&
            bench.Wire(0, SecondNode, "Result", holder, "Second") &&
            bench.Wire(0, holder, "Out", SwitchNode, "Default") &&
            bench.Wire(0, holder, "Straight", SwitchNode, "High") && bench.Open());
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Epic), {SecondNode, LooseNode}));
    CHECK(bench.Unused(Quality(MaterialQualityLevel::Low), {FirstNode, LooseNode}));
    // High는 출력 Straight만 쓴다. 안의 스위치는 쓰이지 않는다.
    CHECK(bench.Unused(Quality(MaterialQualityLevel::High), {FirstNode, inside, LooseNode}));
    CHECK(bench.Unused(Tier(MaterialPreviewTier::Sm6), {LooseNode}));
    // Clean Up은 접은 노드를 통째로 본다.
    CHECK(bench.CleanUp() == 1 && !bench.Has(LooseNode) && bench.Has(FirstNode));
}

// 상태는 고른 값과 그래프를 따라가고, 멈추면 되돌린다.
TEST(MaterialPreviewState_FollowsTheGraph) {
    StateBench bench(QualityType);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "Default") && bench.Feed(SecondNode, "Low") &&
            bench.Open());
    Allocator& allocator = bench.nodes.env.allocator;
    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator, allocator,
                                                  SharedPtr<ui::TextShaper>(shaper.Value()));
    REQUIRE(canvas);
    MaterialPreviewState state(allocator);
    CHECK(state.Start(canvas.Value(), bench.nodes.catalog).Error() == ErrorCode::NotReady);
    REQUIRE(canvas.Value()->SetModel(bench.model));
    REQUIRE(state.Start(canvas.Value(), bench.nodes.catalog));
    CHECK(state.Start(canvas.Value(), bench.nodes.catalog).Error() == ErrorCode::AlreadyExists);
    state.Update();
    CHECK(!canvas.Value()->IsUnused(LooseNode));

    state.SetQuality(MaterialQualityLevel::Low);
    CHECK(!canvas.Value()->IsUnused(FirstNode));
    state.Update();
    CHECK(canvas.Value()->IsUnused(FirstNode) && canvas.Value()->IsUnused(LooseNode) &&
          !canvas.Value()->IsUnused(SecondNode));

    // Low의 연결을 끊으면 Default를 따라간다. 되돌리면 다시 Low다.
    const GraphEdge low = NodeAssetsBench::Edge(SecondNode, bench.nodes.Intern("Result"),
                                                SwitchNode, bench.nodes.Intern("Low"));
    REQUIRE(
        bench.Edit([&](const editor::MaterialGraphEditContext&, GraphCommandList& list) noexcept {
            return list.Disconnect(NodeAssetsGraph, low);
        }));
    state.Update();
    CHECK(!canvas.Value()->IsUnused(FirstNode) && canvas.Value()->IsUnused(SecondNode));
    REQUIRE(bench.model->Undo().IsSuccess());
    state.Update();
    CHECK(canvas.Value()->IsUnused(FirstNode) && !canvas.Value()->IsUnused(SecondNode));

    // 노드를 끄는 동안에는 미룬다.
    REQUIRE(bench.model->BeginInteraction(Text(Invariant("Move")), &state).IsSuccess());
    state.SetQuality(MaterialQualityLevel::None);
    state.Update();
    CHECK(canvas.Value()->IsUnused(FirstNode));
    REQUIRE(bench.model->CancelInteraction(&state).IsSuccess());
    state.Update();
    CHECK(!canvas.Value()->IsUnused(FirstNode) && !canvas.Value()->IsUnused(LooseNode));

    state.SetTier(MaterialPreviewTier::Sm5);
    state.Update();
    CHECK(canvas.Value()->IsUnused(LooseNode));
    state.Stop();
    CHECK(!canvas.Value()->IsUnused(LooseNode));
    (void)canvas.Value()->SetModel({});
}

// 스위치 파라미터의 기본값을 고치면 다시 계산한다.
TEST(MaterialPreviewState_FollowsEditedValues) {
    StateBench bench(SwitchParameterType, true);
    REQUIRE(bench.ok && bench.Feed(FirstNode, "A") && bench.Feed(SecondNode, "B") && bench.Open());
    Allocator& allocator = bench.nodes.env.allocator;
    auto shaper = SharedPtr<editor::test::GraphViewTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator, allocator,
                                                  SharedPtr<ui::TextShaper>(shaper.Value()));
    REQUIRE(canvas && canvas.Value()->SetModel(bench.model));
    MaterialPreviewState state(allocator);
    REQUIRE(state.Start(canvas.Value(), bench.nodes.catalog));
    state.SetHidesDisabled(true);
    state.Update();
    CHECK(canvas.Value()->IsUnused(SecondNode) && !canvas.Value()->IsUnused(FirstNode));

    const rocks::material::MaterialNodeDefinition* definition =
        bench.nodes.catalog.Catalog().Find(bench.nodes.Intern(SwitchParameterType));
    REQUIRE(definition != nullptr && definition->propertiesSchema != nullptr);
    NodePropertyWriter writer(allocator, definition->propertiesSchema());
    REQUIRE(writer.WriteBool("defaultValue", false));
    auto bytes = writer.Finish();
    REQUIRE(bytes);
    REQUIRE(
        bench.Edit([&](const editor::MaterialGraphEditContext&, GraphCommandList& list) noexcept {
            return list.SetNodeProperties(NodeAssetsGraph, SwitchNode, bytes.Value().View());
        }));
    state.Update();
    CHECK(canvas.Value()->IsUnused(FirstNode) && !canvas.Value()->IsUnused(SecondNode));
    state.Stop();
    (void)canvas.Value()->SetModel({});
}

} // namespace material_preview_state_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
