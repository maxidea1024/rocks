#include "../Private/NodePreviews/MaterialNodeViewing.h"
#include "../Private/NodeTitles/MaterialAssetTitles.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphMutatorModel.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 뷰포트로 보는 노드 고르기의 시험이다(Docs/Design/MaterialEditor 12.5b절 MED51).
#if ROCKS_WITH_EDITOR_DATA

namespace material_node_viewing_tests_file {

using namespace material_node_assets_test;
using editor::GraphMutatorModel;
using editor::GraphViewModel;
using editor::MaterialAssetTitles;
using editor::MaterialNodeViewing;

namespace {

constexpr Guid ViewedOutput{0x4e56, 1};
constexpr Guid ViewedSum{0x4e56, 2};
constexpr Guid ViewedMake{0x4e56, 3};
constexpr Guid ViewedBreak{0x4e56, 4};
constexpr Guid ViewedDot{0x4e56, 5};
constexpr Guid ViewedBool{0x4e56, 6};
constexpr Guid ViewedAbsent{0x4e56, 99};

// 노드 몇 개가 있는 그래프와 그 노드를 보는 부품이다.
struct ViewingBench {
    ViewingBench() noexcept : document(nodes.env.allocator), layout(nodes.env.allocator) {
        ok = Make();
    }

    ~ViewingBench() {
        if (viewing) {
            viewing->Release();
        }
    }

    bool Make() noexcept {
        Allocator& allocator = nodes.env.allocator;
        document.domain = nodes.Intern(rocks::material::MaterialDomainName);
        document.mainGraph = NodeAssetsGraph;
        Graph main(allocator);
        main.id = NodeAssetsGraph;
        GraphLayout place(allocator);
        place.graph = NodeAssetsGraph;
        if (!nodes.ok || !document.graphs.TryPushBack(Move(main)) ||
            !layout.graphs.TryPushBack(Move(place))) {
            return false;
        }

        auto made = GraphMutatorModel::TryMake(allocator, document, layout,
                                               nodes.catalog.MutableRegistry(), nodes.ids);
        if (!made) {
            return false;
        }

        model = Move(made.Value());
        auto named = SharedPtr<MaterialAssetTitles>::TryMake(
            allocator, allocator,
            MaterialAssetTitles::Sources{.index = nodes.project.index,
                                         .packages = *nodes.set,
                                         .catalog = nodes.catalog.Catalog()});
        if (!named) {
            return false;
        }

        auto viewer = SharedPtr<MaterialNodeViewing>::TryMake(
            allocator, allocator,
            MaterialNodeViewing::Args{.model = SharedPtr<GraphViewModel>(model),
                                      .catalog = nodes.catalog.Catalog(),
                                      .readRevision = Delegate<uint64()>::CreateLambda(
                                          [this]() noexcept { return revision; }),
                                      .isAvailable = Delegate<bool()>::CreateLambda(
                                          [this]() noexcept { return available; }),
                                      .show = Delegate<bool(Guid, const Text&)>::CreateLambda(
                                          [this](Guid node, const Text& banner) noexcept {
                                              if (refuses && !(node == Guid{})) {
                                                  return false;
                                              }

                                              ++shows;
                                              shown = node;
                                              bannerShown = !banner.IsEmpty();
                                              return true;
                                          }),
                                      .titles = named.Value()});
        if (!viewer) {
            return false;
        }

        viewing = Move(viewer.Value());
        GraphCommandList list(allocator);
        return Insert(list, ViewedOutput, rocks::material::MaterialOutputNodeTypeName) &&
               Insert(list, ViewedSum, "Material.Add") &&
               Insert(list, ViewedMake, "Material.MakeAttributes") &&
               Insert(list, ViewedBreak, "Material.BreakAttributes") &&
               Insert(list, ViewedDot, nodegraph::RerouteNodeTypeName) &&
               Insert(list, ViewedBool, "Material.StaticBool") && Run(list);
    }

    bool Insert(GraphCommandList& list, Guid id, StringView type) noexcept {
        const bool isMaterial = nodes.catalog.Catalog().Find(nodes.Intern(type)) != nullptr;
        return nodes.AddNode(list, id, type,
                             isMaterial ? nodes.Record(type) : Array<uint8>(nodes.env.allocator));
    }

    bool Run(const GraphCommandList& list) noexcept {
        ++revision;
        const bool applied = model->Execute(list, Text(Invariant("Edit"))).IsSuccess();
        CHECK(applied);
        return applied;
    }

    bool Remove(Guid node) noexcept {
        GraphCommandList list(nodes.env.allocator);
        return list.RemoveNodes(NodeAssetsGraph, Span<const Guid>(&node, 1)).IsOk() && Run(list);
    }

    NodeAssetsBench nodes;
    GraphDocument document;
    GraphDocumentLayout layout;
    SharedPtr<GraphMutatorModel> model;
    SharedPtr<MaterialNodeViewing> viewing;
    uint64 revision = 1;
    uint32 shows = 0;
    Guid shown{};
    bool bannerShown = false;
    bool available = true;
    bool refuses = false;
    bool ok = false;
};

} // namespace

// 고르면 보이고 다시 고르면 멈춘다. 다른 노드를 고르면 옮겨 간다. 볼 수 없는 노드와 0은 멈춘다.
TEST(MaterialNodeViewing_Toggles) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    MaterialNodeViewing& viewing = *bench.viewing;
    viewing.Toggle(ViewedSum);
    CHECK(bench.shown == ViewedSum && bench.bannerShown && bench.shows == 1);
    CHECK(viewing.IsViewing(ViewedSum) && !viewing.IsViewing(ViewedDot));
    viewing.Toggle(ViewedDot);
    CHECK(bench.shown == ViewedDot && bench.shows == 2);
    viewing.Toggle(ViewedDot);
    CHECK(bench.shown == Guid{} && !bench.bannerShown && bench.shows == 3);
    CHECK(viewing.ViewedNode() == Guid{} && !viewing.IsViewing(ViewedDot));

    // 멈춘 채로 멈추면 알릴 것이 없다.
    viewing.Toggle(Guid{});
    CHECK(bench.shows == 3);
    for (const Guid& other : {ViewedOutput, ViewedAbsent, Guid{}}) {
        viewing.Toggle(ViewedSum);
        CHECK(bench.shown == ViewedSum);
        viewing.Toggle(other);
        CHECK(bench.shown == Guid{});
    }
}

// 결과 노드와 없는 노드는 볼 수 없다. 메뉴에는 Static Bool이 없지만 단축키로는
// 된다.
TEST(MaterialNodeViewing_Nodes) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    const MaterialNodeViewing& viewing = *bench.viewing;
    CHECK(viewing.CanView(ViewedSum) && viewing.HasMenuEntry(ViewedSum));
    CHECK(viewing.CanView(ViewedDot) && viewing.HasMenuEntry(ViewedDot));
    CHECK(viewing.CanView(ViewedBreak) && viewing.HasMenuEntry(ViewedBreak));
    CHECK(viewing.CanView(ViewedBool) && !viewing.HasMenuEntry(ViewedBool));
    CHECK(!viewing.CanView(ViewedOutput) && !viewing.HasMenuEntry(ViewedOutput));
    CHECK(!viewing.CanView(ViewedAbsent) && !viewing.HasMenuEntry(ViewedAbsent));
}

// Break Material Attributes는 입력에 이어진 노드를 본다. 그때 Break를 다시 고르면 멈춘다. 이어진
// 것이 없으면 Break 자신이다.
TEST(MaterialNodeViewing_FollowsBreakAttributes) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    MaterialNodeViewing& viewing = *bench.viewing;
    viewing.Toggle(ViewedBreak);
    CHECK(bench.shown == ViewedBreak);
    viewing.Toggle(ViewedBreak);
    CHECK(bench.shown == Guid{});

    GraphCommandList list(bench.nodes.env.allocator);
    REQUIRE(
        list.InsertEdge(NodeAssetsGraph,
                        NodeAssetsBench::Edge(ViewedMake, bench.nodes.Intern("Result"), ViewedBreak,
                                              bench.nodes.Intern("MaterialAttributes"))));
    REQUIRE(bench.Run(list));
    viewing.Toggle(ViewedBreak);
    CHECK(bench.shown == ViewedMake && viewing.IsViewing(ViewedBreak));
    viewing.Toggle(ViewedBreak);
    CHECK(bench.shown == Guid{});
}

// 보던 노드를 지우면 멈추고 되살려도 멈춘 채다. 다른 노드를 지우는 것은 상관없다.
TEST(MaterialNodeViewing_RemovedNodeStops) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    MaterialNodeViewing& viewing = *bench.viewing;
    viewing.Toggle(ViewedSum);
    REQUIRE(bench.Remove(ViewedDot));
    viewing.Update();
    CHECK(bench.shown == ViewedSum && bench.shows == 1);
    REQUIRE(bench.Remove(ViewedSum));
    viewing.Update();
    CHECK(bench.shown == Guid{} && !bench.bannerShown);
    REQUIRE(bench.model->Undo().IsSuccess());
    ++bench.revision;
    viewing.Update();
    CHECK(bench.shown == Guid{} && bench.shows == 2);
}

// 보이지 못한 노드는 보는 것이 아니다. 보던 노드가 있으면 그대로 두고, 다시 고르면 다시 해 본다.
TEST(MaterialNodeViewing_RefusedNode) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    MaterialNodeViewing& viewing = *bench.viewing;
    bench.refuses = true;
    viewing.Toggle(ViewedSum);
    CHECK(bench.shows == 0 && viewing.ViewedNode() == Guid{});
    bench.refuses = false;
    viewing.Toggle(ViewedSum);
    CHECK(viewing.IsViewing(ViewedSum) && bench.shows == 1);
    bench.refuses = true;
    viewing.Toggle(ViewedDot);
    CHECK(viewing.IsViewing(ViewedSum) && bench.shown == ViewedSum && bench.shows == 1);
    viewing.Toggle(ViewedSum);
    CHECK(viewing.ViewedNode() == Guid{} && bench.shown == Guid{});
}

// 볼 수 없는 창에서는 고를 수 없고, 보던 노드는 멈춘다. 놓은 뒤에는 아무것도 하지 않는다.
TEST(MaterialNodeViewing_Unavailable) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    MaterialNodeViewing& viewing = *bench.viewing;
    bench.available = false;
    viewing.Toggle(ViewedSum);
    CHECK(bench.shows == 0 && !viewing.IsAvailable());
    bench.available = true;
    viewing.Toggle(ViewedSum);
    bench.available = false;
    viewing.Update();
    CHECK(bench.shown == Guid{} && bench.shows == 2);

    bench.available = true;
    viewing.Toggle(ViewedSum);
    viewing.Release();
    CHECK(bench.shows == 3 && viewing.ViewedNode() == Guid{} && !viewing.IsAvailable());
    viewing.Toggle(ViewedSum);
    viewing.Update();
    CHECK(bench.shows == 3 && !viewing.CanView(ViewedSum));
}

// 보는 노드가 부르는 함수의 이름이 바뀌면 그래프를 고치지 않아도 띠를 고친다.
TEST(MaterialNodeViewing_FollowsAssetNames) {
    ViewingBench bench;
    REQUIRE(bench.ok);
    constexpr Guid ViewedCall{0x4e56, 9};
    GraphCommandList list(bench.nodes.env.allocator);
    REQUIRE(bench.nodes.AddNode(list, ViewedCall, "Material.FunctionCall",
                                bench.nodes.CallRecord(FirstFunctionId)));
    REQUIRE(bench.Run(list));
    bench.viewing->Toggle(ViewedCall);
    REQUIRE(bench.shown == ViewedCall && bench.shows == 1);
    bench.viewing->Update();
    CHECK(bench.shows == 1);

    REQUIRE(bench.nodes.ExposeFunction(FirstFunctionId, "Blend Layers"));
    bench.viewing->Update();
    CHECK(bench.shows == 2 && bench.shown == ViewedCall);
    bench.viewing->Update();
    CHECK(bench.shows == 2);
}

} // namespace material_node_viewing_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
