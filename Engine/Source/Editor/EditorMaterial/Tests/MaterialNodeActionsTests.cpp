#include "../../GraphView/Tests/GraphViewTestShaper.h"
#include "../Private/GraphTools/MaterialNodeActions.h"
#include "../Private/MaterialNodeFavorites.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphHit.h>
#include <TestSupport/Test.h>

// 노드 메뉴와 핀 메뉴의 머티리얼 명령 시험이다(Docs/Design/MaterialEditor 13.4절): 어떤 노드에
// 어떤 명령이 서고, 지금 고른 노드로 할 수 있는지, 실행한 뒤 무엇이 골라지는지.
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_actions_tests_file {

using namespace material_graph_tools_test;
using editor::GraphCanvas;
using editor::GraphPinRef;
using editor::MaterialNodeAction;
using editor::MaterialNodeActions;
using editor::MaterialNodeFavorites;
using nodegraph::PinDirection;

namespace {

constexpr StringView ConstantType = "Material.Constant";
constexpr StringView ScalarType = "Material.ScalarParameter";
constexpr StringView VectorType = "Material.VectorParameter";
constexpr StringView MaskType = "Material.ComponentMask";
constexpr StringView FunctionOutputType = "Material.FunctionOutput";

// 명령까지 갖춘 시험대다.
struct StartedActions {
    explicit StartedActions(GraphToolsBench& bench) noexcept
        : favorites(bench.nodes.env.allocator), actions(bench.nodes.env.allocator) {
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
        ok = actions
                 .Start({.canvas = canvas,
                         .assets = bench.nodes.assets.Get(),
                         .catalog = &bench.nodes.catalog.Catalog(),
                         .favorites = &favorites})
                 .IsOk();
    }

    ~StartedActions() {
        actions.Stop();
        if (canvas) {
            (void)canvas->SetModel({});
        }
    }

    void Select(std::initializer_list<Guid> nodes) noexcept {
        canvas->SetSelection(Span<const Guid>(nodes.begin(), nodes.size()));
    }

    // 고른 노드가 하나면 그 노드다(아니면 0).
    Guid Selected() const noexcept {
        return canvas->Selection().Count() == 1 ? *canvas->Selection().begin() : Guid{};
    }

    SharedPtr<GraphCanvas> canvas;
    MaterialNodeFavorites favorites;
    MaterialNodeActions actions;
    bool ok = false;
};

// 종류가 type인 주 그래프 노드의 수다.
usize CountOf(GraphToolsBench& bench, StringView type) noexcept {
    const Name name = bench.nodes.Intern(type);
    usize count = 0;
    for (const GraphNode& node : bench.Main().nodes) {
        count += node.type == name ? 1 : 0;
    }

    return count;
}

} // namespace

// 메뉴에는 누른 노드의 종류에 맞는 명령만 선다. ComponentMask 만들기는 단축키만 있다.
TEST(MaterialNodeActions_OfferedByNodeType) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid constant = ToolNode(1);
    const Guid scalar = ToolNode(2);
    const Guid sample = ToolNode(3);
    const Guid object = ToolNode(4);
    const Guid declaration = ToolNode(5);
    const Guid usage = ToolNode(6);
    const Guid reroute = ToolNode(7);
    const Guid sum = ToolNode(8);
    REQUIRE(bench.Add(0, constant, ConstantType) && bench.Add(0, scalar, ScalarType) &&
            bench.Add(0, sample, SampleType) && bench.Add(0, object, ObjectType) &&
            bench.Add(0, declaration, DeclarationType) && bench.AddUsage(0, usage, declaration) &&
            bench.Add(0, reroute, bench.nodes.catalog.Registry().RerouteType(), {}) &&
            bench.Add(0, sum, SumType));
    REQUIRE(bench.Open());
    StartedActions started(bench);
    REQUIRE(started.ok);

    struct Expected {
        Guid node;
        MaterialNodeAction action;
    };
    const Expected expected[] = {{constant, MaterialNodeAction::ConvertToParameter},
                                 {scalar, MaterialNodeAction::ConvertToConstant},
                                 {sample, MaterialNodeAction::UseCurrentTexture},
                                 {sample, MaterialNodeAction::ConvertToTextureObject},
                                 {sample, MaterialNodeAction::ConvertToParameter},
                                 {object, MaterialNodeAction::UseCurrentTexture},
                                 {object, MaterialNodeAction::ConvertToTextureSample},
                                 {object, MaterialNodeAction::ConvertToParameter},
                                 {declaration, MaterialNodeAction::SelectRerouteUsages},
                                 {declaration, MaterialNodeAction::CreateRerouteUsage},
                                 {declaration, MaterialNodeAction::ConvertToReroute},
                                 {usage, MaterialNodeAction::SelectRerouteDeclaration},
                                 {usage, MaterialNodeAction::ConvertToReroute},
                                 {reroute, MaterialNodeAction::ConvertToNamedReroute}};
    const Guid nodes[] = {constant, scalar, sample, object, declaration, usage, reroute, sum};
    for (const Guid& node : nodes) {
        for (usize index = 0; index < static_cast<usize>(MaterialNodeAction::Count); ++index) {
            const auto action = static_cast<MaterialNodeAction>(index);
            bool isExpected = false;
            // 머티리얼 노드에는 즐겨찾기에 넣는 명령이 늘 있다(재경유는 공통 종류다).
            isExpected = action == MaterialNodeAction::AddToFavorites && !(node == reroute);
            for (const Expected& pair : expected) {
                isExpected = isExpected || (pair.node == node && pair.action == action);
            }

            CHECK(started.actions.IsOffered(action, node) == isExpected);
        }
    }

    CHECK(!started.actions.IsOffered(MaterialNodeAction::ConvertToParameter, ToolNode(99)));
}

// 종류를 바꾸는 명령은 고른 노드 가운데 바꿀 수 있는 것만 바꾸고 새 노드를 고른다. undo 하나로
// 돌아온다. 읽기 전용이면 하지 않는다.
TEST(MaterialNodeActions_ConvertsTheSelection) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid constant = ToolNode(1);
    const Guid color = ToolNode(2);
    const Guid sum = ToolNode(3);
    REQUIRE(bench.Add(0, constant, ConstantType) && bench.Add(0, color, ColorType) &&
            bench.Add(0, sum, SumType));
    REQUIRE(bench.Wire(0, color, "Result", sum, "A"));
    REQUIRE(bench.Open());
    StartedActions started(bench);
    REQUIRE(started.ok);
    CHECK(!started.actions.CanRun(MaterialNodeAction::ConvertToParameter));
    started.Select({sum});
    CHECK(!started.actions.CanRun(MaterialNodeAction::ConvertToParameter));

    started.Select({constant, color, sum});
    REQUIRE(started.actions.CanRun(MaterialNodeAction::ConvertToParameter));
    CHECK(!started.actions.CanRun(MaterialNodeAction::ConvertToConstant));
    // 하나를 골라야 하는 명령이다.
    CHECK(!started.actions.CanRun(MaterialNodeAction::ConvertToReroute));
    started.actions.Run(MaterialNodeAction::ConvertToParameter);
    CHECK(!bench.Has(constant) && !bench.Has(color) && bench.Has(sum));
    CHECK(CountOf(bench, ScalarType) == 1 && CountOf(bench, VectorType) == 1);
    CHECK(started.canvas->Selection().Count() == 2);
    CHECK(!started.canvas->Selection().Contains(sum));

    REQUIRE(bench.model->Undo().IsSuccess());
    CHECK(bench.Has(constant) && bench.Has(color) && CountOf(bench, ScalarType) == 0);

    started.actions.Stop();
    started.Select({constant});
    CHECK(!started.actions.CanRun(MaterialNodeAction::ConvertToParameter));
    CHECK(!started.actions.IsOffered(MaterialNodeAction::ConvertToParameter, constant));
}

// 재경유를 이름 있는 재경유로 바꾸고 되돌린다. 사용이 다른 그래프에 있으면 되돌릴 수 없다.
TEST(MaterialNodeActions_NamedReroutes) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid color = ToolNode(1);
    const Guid reroute = ToolNode(2);
    const Guid sum = ToolNode(3);
    const Guid far = ToolNode(4);
    const Guid farUsage = ToolNode(5);
    REQUIRE(bench.Add(0, color, ColorType) &&
            bench.Add(0, reroute, bench.nodes.catalog.Registry().RerouteType(), {}) &&
            bench.Add(0, sum, SumType) && bench.Add(0, far, DeclarationType) &&
            bench.AddCollapsed(InnerGraph, ToolNode(10), ToolNode(11), ToolNode(12)) &&
            bench.AddUsage(1, farUsage, far));
    REQUIRE(bench.Wire(0, color, "Result", reroute, "In") &&
            bench.Wire(0, reroute, "Out", sum, "A"));
    REQUIRE(bench.Open());
    StartedActions started(bench);
    REQUIRE(started.ok);

    started.Select({reroute});
    REQUIRE(started.actions.CanRun(MaterialNodeAction::ConvertToNamedReroute));
    started.actions.Run(MaterialNodeAction::ConvertToNamedReroute);
    const Guid declaration = started.Selected();
    CHECK(!bench.Has(reroute) && CountOf(bench, UsageType) == 1);
    REQUIRE(bench.Find(declaration) != nullptr);
    CHECK(bench.HasWire(color, "Result", declaration, "Input"));

    // 찾기 화면이 없으면 사용 노드를 보일 곳이 없다.
    CHECK(!started.actions.CanRun(MaterialNodeAction::SelectRerouteUsages));
    REQUIRE(started.actions.CanRun(MaterialNodeAction::CreateRerouteUsage));
    started.actions.Run(MaterialNodeAction::CreateRerouteUsage);
    const Guid usage = started.Selected();
    CHECK(CountOf(bench, UsageType) == 2);
    REQUIRE(started.actions.CanRun(MaterialNodeAction::SelectRerouteDeclaration));
    started.actions.Run(MaterialNodeAction::SelectRerouteDeclaration);
    CHECK(started.Selected() == declaration);

    started.Select({usage});
    REQUIRE(started.actions.CanRun(MaterialNodeAction::ConvertToReroute));
    started.actions.Run(MaterialNodeAction::ConvertToReroute);
    CHECK(CountOf(bench, UsageType) == 0 && !bench.Has(declaration));
    const Guid plain = started.Selected();
    CHECK(bench.HasWire(color, "Result", plain, "In") && bench.HasWire(plain, "Out", sum, "A"));

    started.Select({far});
    CHECK(started.actions.IsOffered(MaterialNodeAction::ConvertToReroute, far));
    CHECK(!started.actions.CanRun(MaterialNodeAction::ConvertToReroute));
}

// 고른 노드 하나의 종류를 넣고 뺀다. 그래프를 고치지 않는다.
TEST(MaterialNodeActions_Favorites) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid sum = ToolNode(1);
    const Guid otherSum = ToolNode(2);
    const Guid output = ToolNode(3);
    REQUIRE(bench.Add(0, sum, SumType) && bench.Add(0, otherSum, SumType) &&
            bench.Add(0, output, rocks::material::MaterialOutputNodeTypeName) && bench.Open());
    StartedActions started(bench);
    REQUIRE(started.ok);
    started.Select({output});
    CHECK(!started.actions.CanRun(MaterialNodeAction::AddToFavorites));
    started.Select({sum, otherSum});
    CHECK(!started.actions.CanRun(MaterialNodeAction::AddToFavorites));
    started.Select({sum});
    REQUIRE(started.actions.CanRun(MaterialNodeAction::AddToFavorites));
    const uint64 revision = started.favorites.Revision();
    started.actions.Run(MaterialNodeAction::AddToFavorites);
    CHECK(started.favorites.Contains(SumType) && started.favorites.Types().Size() == 1);
    CHECK(started.favorites.Revision() > revision && !bench.model->CanUndo());
    CHECK(started.actions.IsOffered(MaterialNodeAction::RemoveFromFavorites, otherSum));
    CHECK(!started.actions.IsOffered(MaterialNodeAction::AddToFavorites, otherSum));
    started.actions.Run(MaterialNodeAction::RemoveFromFavorites);
    CHECK(started.favorites.Types().IsEmpty());
}

// ComponentMask는 고른 노드 없이 만들고 새 노드를 고른다.
TEST(MaterialNodeActions_CreatesAComponentMask) {
    GraphToolsBench bench;
    REQUIRE(bench.ok && bench.Add(0, ToolNode(1), ColorType) && bench.Open());
    StartedActions started(bench);
    REQUIRE(started.ok);
    REQUIRE(started.actions.CanRun(MaterialNodeAction::CreateComponentMask));
    started.actions.Run(MaterialNodeAction::CreateComponentMask);
    CHECK(CountOf(bench, MaskType) == 1);
    const GraphNode* made = bench.Find(started.Selected());
    REQUIRE(made != nullptr);
    CHECK(made->type == bench.nodes.Intern(MaskType));
}

// 핀 명령: 파라미터를 만들어 고르고, 다른 노드의 입력에 바로 잇는다. 이을 수 없는 두 핀은 그대로다.
TEST(MaterialNodeActions_PinCommands) {
    GraphToolsBench bench;
    REQUIRE(bench.ok);
    const Guid color = ToolNode(1);
    const Guid sum = ToolNode(2);
    const Guid output = ToolNode(3);
    // 함수의 출력은 함수의 그래프에만 있는 종류다.
    bench.document.domain = bench.nodes.Intern(rocks::material::MaterialFunctionDomainName);
    REQUIRE(bench.Add(0, color, ColorType) && bench.Add(0, sum, SumType) &&
            bench.Add(0, output, FunctionOutputType));
    REQUIRE(bench.Open());
    StartedActions started(bench);
    REQUIRE(started.ok);
    const auto pin = [&bench](Guid node, StringView key, PinDirection direction) noexcept {
        return GraphPinRef{.node = node, .pin = bench.nodes.Intern(key), .direction = direction};
    };
    REQUIRE(started.actions.PromotePin(pin(sum, "A", PinDirection::Input)));
    const Guid parameter = started.Selected();
    CHECK(bench.Find(parameter) != nullptr && bench.HasWire(parameter, "Result", sum, "A"));

    REQUIRE(started.actions.ConnectPins(pin(color, "Result", PinDirection::Output),
                                        pin(output, "A", PinDirection::Input)));
    CHECK(bench.HasWire(color, "Result", output, "A"));
    // 다시 이으면 옛 연결이 바뀐다.
    REQUIRE(started.actions.ConnectPins(pin(sum, "Result", PinDirection::Output),
                                        pin(output, "A", PinDirection::Input)));
    CHECK(bench.HasWire(sum, "Result", output, "A") &&
          !bench.HasWire(color, "Result", output, "A"));
    // Add의 두 입력은 지울 수 있는 핀이 아니다.
    CHECK(!started.actions.DeletePin(pin(sum, "B", PinDirection::Input)));
}

} // namespace material_node_actions_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
