#include "../Private/MaterialFindWords.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <GraphView/GraphFindTerms.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 노드의 검색 글 시험이다(Docs/Design/MaterialEditor 10.2절 MEF3·MEF4): 노드마다 다른
// 이름과 가리키는 에셋의 이름, 함수 안(두 단계, 돌아서 부르는 함수, 인스턴스, 읽지 못하는 함수)에서
// 찾기.
#if ROCKS_WITH_EDITOR_DATA

namespace material_find_words_tests_file {

using namespace material_node_assets_test;
using editor::GraphFindTerms;
using editor::GraphFindWords;
using editor::MaterialFindWords;

namespace {

constexpr Guid ScalarNode{0x4e41, 20};
constexpr Guid TextureNode{0x4e41, 21};
constexpr Guid DeclarationNode{0x4e41, 22};
constexpr Guid UsageNode{0x4e41, 23};
constexpr Guid LostUsageNode{0x4e41, 24};
constexpr Guid BrokenNode{0x4e41, 25};
constexpr Guid NestedCallNode{0x4e41, 26};

struct FindWordsBench {
    FindWordsBench() noexcept {
        if (!bench.ok) {
            return;
        }

        auto made = UniquePtr<MaterialFindWords>::TryMake(
            bench.env.allocator, bench.env.allocator,
            MaterialFindWords::Sources{.assets = *bench.assets,
                                       .packages = *bench.set,
                                       .index = bench.project.index,
                                       .catalog = bench.catalog.Catalog(),
                                       .registry = bench.catalog.Registry()});
        if (made) {
            words = Move(made.Value());
            ok = true;
        }
    }

    // field 하나만 쓴 type의 Record다.
    Array<uint8> Named(StringView type, StringView field, StringView value) noexcept {
        NodePropertyWriter writer(
            bench.env.allocator,
            bench.catalog.Catalog().Find(bench.Intern(type))->propertiesSchema());
        CHECK(writer.WriteText(field, value));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(bench.env.allocator);
    }

    // declaration을 쓰는 재경유의 Record다.
    Array<uint8> Usage(Guid declaration) noexcept {
        NodePropertyWriter writer(bench.env.allocator,
                                  bench.catalog.Catalog()
                                      .Find(bench.Intern("Material.NamedRerouteUsage"))
                                      ->propertiesSchema());
        CHECK(writer.WriteGuid("declaration", declaration));
        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(bench.env.allocator);
    }

    bool Add(Guid id, StringView type, const Array<uint8>& properties) noexcept {
        GraphCommandList list(bench.env.allocator);
        return bench.AddNode(list, id, type, properties) && bench.Apply(list);
    }

    // node의 검색 글이다.
    GraphFindWords Describe(Guid node) noexcept {
        GraphFindWords out(bench.env.allocator);
        const GraphReadView view = bench.mutator->View();
        const Graph* graph = view.FindGraph(NodeAssetsGraph);
        const GraphNode* found = view.FindNode(*graph, node);
        CHECK(found != nullptr);
        CHECK(found != nullptr && words->Describe(view, *graph, *found, out));
        return out;
    }

    // 새 검색 하나로 function을 부르는 노드 안에 search가 있는지다.
    bool Inside(uint64 function, StringView search) noexcept {
        words->BeginSearch();
        return AlsoInside(function, search);
    }

    // 하던 검색에서 묻는다.
    bool AlsoInside(uint64 function, StringView search) noexcept {
        GraphFindTerms terms(bench.env.allocator);
        CHECK(terms.Parse(search));
        GraphNode call(bench.env.allocator);
        call.id = CallNode;
        call.type = bench.Intern("Material.FunctionCall");
        Array<uint8> properties(bench.env.allocator);
        CHECK(bench.WithReference(call.type, bench.Record("Material.FunctionCall").View(),
                                  "materialFunction", FixedId(function), properties));
        CHECK(call.properties.bytes.TryAppend(properties.View()));
        return words->MatchesInside(call, terms);
    }

    // asset 함수의 그래프에 function을 부르는 노드를 더한다.
    bool AddCall(uint64 asset, uint64 function) noexcept {
        Array<uint8> properties(bench.env.allocator);
        const Name type = bench.Intern("Material.FunctionCall");
        if (!bench.WithReference(type, bench.Record("Material.FunctionCall").View(),
                                 "materialFunction", FixedId(function), properties)) {
            return false;
        }

        return WithBorrow<MaterialFunction>(
            bench.set->Registry(), RepresentativeOf(*bench.set, asset),
            [&](MaterialFunction& value) noexcept {
                GraphNode node(bench.set->Registry().ObjectAllocator());
                node.id = NestedCallNode;
                node.type = type;
                node.typeSchemaVersion = 1;
                return node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                       value.graph.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
            });
    }

    NodeAssetsBench bench;
    UniquePtr<MaterialFindWords> words;
    bool ok = false;
};

bool HasText(const GraphFindWords& words, StringView text) noexcept {
    return words.text.View().Find(text) != StringView::NotFound;
}

} // namespace

// 노드마다 다른 이름과 가리키는 에셋의 이름이다. 재경유를 쓰는 노드는 선언 노드의 이름이다.
TEST(MaterialFindWords_NamesAndAssets) {
    FindWordsBench find;
    REQUIRE(find.ok);
    NodeAssetsBench& bench = find.bench;
    constexpr StringView Sample = "Material.TextureSample";
    REQUIRE(find.Add(ScalarNode, "Material.ScalarParameter",
                     find.Named("Material.ScalarParameter", "parameterName", "Glow")));
    REQUIRE(
        find.Add(TextureNode, Sample, bench.Filled(Sample, {FixedId(NormalTextureId), AssetId{}})));
    REQUIRE(find.Add(DeclarationNode, "Material.NamedRerouteDeclaration",
                     find.Named("Material.NamedRerouteDeclaration", "name", "Shared Wire")));
    REQUIRE(find.Add(UsageNode, "Material.NamedRerouteUsage", find.Usage(DeclarationNode)));
    REQUIRE(find.Add(LostUsageNode, "Material.NamedRerouteUsage", find.Usage(BrokenNode)));

    CHECK(find.Describe(ScalarNode).name.View() == "Glow");
    const GraphFindWords texture = find.Describe(TextureNode);
    CHECK(texture.name.IsEmpty() && HasText(texture, "t_normal"));
    const GraphFindWords call = find.Describe(CallNode);
    CHECK(call.name.View() == "MF_First");
    CHECK(find.Describe(DeclarationNode).name.View() == "Shared Wire");
    CHECK(find.Describe(UsageNode).name.View() == "Shared Wire");
    CHECK(find.Describe(LostUsageNode).name.IsEmpty());
    const GraphFindWords constant = find.Describe(ConstantNode);
    CHECK(constant.name.IsEmpty() && constant.text.View().IsEmpty());
}

// 읽지 못하는 속성은 찾기를 멈추지 않는다.
TEST(MaterialFindWords_BrokenPropertiesAreSkipped) {
    FindWordsBench find;
    REQUIRE(find.ok);
    const GraphReadView view = find.bench.mutator->View();
    GraphNode node(find.bench.env.allocator);
    node.id = BrokenNode;
    node.type = find.bench.Intern("Material.ScalarParameter");
    for (uint8 byte = 1; byte < 6; ++byte) {
        REQUIRE(node.properties.bytes.TryPushBack(byte));
    }

    GraphFindWords out(find.bench.env.allocator);
    CHECK(find.words->Describe(view, *view.FindGraph(NodeAssetsGraph), node, out));
    CHECK(out.name.IsEmpty() && out.text.View().IsEmpty());
}

// 함수 안의 이름을 찾는다. 두 단계 안도 찾고, 서로 부르는 함수에서도 끝난다. 읽지 못하는 함수와
// 비어 있는 함수는 맞지 않는다.
TEST(MaterialFindWords_SearchesInsideFunctions) {
    FindWordsBench find;
    REQUIRE(find.ok);
    CHECK(find.Inside(SecondFunctionId, "extra"));
    CHECK(find.Inside(FunctionInstanceId, "extra"));
    CHECK(!find.Inside(FirstFunctionId, "extra"));
    CHECK(!find.Inside(LooseInstanceId, "extra") && !find.Inside(BrokenFunctionId, "extra"));
    CHECK(!find.Inside(AbsentAssetId, "extra"));

    REQUIRE(find.AddCall(FirstFunctionId, SecondFunctionId));
    REQUIRE(find.AddCall(SecondFunctionId, FirstFunctionId));
    CHECK(find.Inside(FirstFunctionId, "extra"));
    // 안에서 부르는 함수의 이름도 그 노드의 이름이다.
    CHECK(find.Inside(FirstFunctionId, "mf_second"));
    CHECK(!find.Inside(FirstFunctionId, "nothinghere"));
    // 서로 부르는 함수의 답은 묻는 차례와 상관없다.
    CHECK(find.Inside(FirstFunctionId, "mf_first") &&
          find.AlsoInside(SecondFunctionId, "mf_first"));
    CHECK(find.Inside(SecondFunctionId, "mf_first") &&
          find.AlsoInside(FirstFunctionId, "mf_first"));
    CHECK(find.Inside(FirstFunctionId, "extra") && find.AlsoInside(SecondFunctionId, "extra"));
    CHECK(find.Inside(SecondFunctionId, "extra") && find.AlsoInside(FirstFunctionId, "extra"));

    // 함수를 부르지 않는 노드는 안이 없다.
    GraphFindTerms terms(find.bench.env.allocator);
    REQUIRE(terms.Parse("extra"));
    const GraphReadView view = find.bench.mutator->View();
    const GraphNode* constant = view.FindNode(*view.FindGraph(NodeAssetsGraph), ConstantNode);
    REQUIRE(constant != nullptr);
    CHECK(!find.words->MatchesInside(*constant, terms));
}

} // namespace material_find_words_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
