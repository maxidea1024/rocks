#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Functions/MaterialFunctionCreate.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionsNodeEnums.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMutator.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 새 머티리얼 함수 그래프의 시험이다(Docs/Design/MaterialEditor 15.6절 11항): 쓰임마다 처음 갖는
// 노드·이름·자리, 핀 id, 빈 문서가 아닐 때의 거절.
namespace material_function_create_tests_file {

using namespace rocks;
using editor::FillNewMaterialFunctionGraph;
using material::BlendInputRelevance;
using material::FunctionInputType;
using material::MaterialFunctionUsage;

namespace {

struct FunctionCreateBench {
    FunctionCreateBench() noexcept
        : names(allocator), namesReady(static_cast<bool>(names.Initialize())),
          catalog(allocator, names), document(allocator), layout(allocator) {
    }

    bool Fill(MaterialFunctionUsage usage) noexcept {
        return namesReady && catalog.Initialize() &&
               FillNewMaterialFunctionGraph(catalog, usage, document, layout) &&
               document.graphs.Size() == 1 && layout.graphs.Size() == 1;
    }

    bool IsType(const nodegraph::GraphNode& node, StringView type) noexcept {
        auto name = names.TryIntern(type);
        return name && node.type == name.Value();
    }

    usize Count(StringView type) noexcept {
        usize count = 0;
        for (const nodegraph::GraphNode& node : document.graphs[0].nodes) {
            count += IsType(node, type) ? 1u : 0u;
        }

        return count;
    }

    Vec2 PlaceOf(Guid node) const noexcept {
        for (const nodegraph::NodeLayout& place : layout.graphs[0].nodes) {
            if (place.node == node) {
                return place.position;
            }
        }

        return {-1.0f, -1.0f};
    }

    // 이름이 name인 레이어 입력이 그 자리와 쓰임으로 있는지다.
    bool HasLayerInput(StringView name, Vec2 position, BlendInputRelevance relevance) noexcept {
        for (const nodegraph::GraphNode& node : document.graphs[0].nodes) {
            if (!IsType(node, material::MaterialFunctionInputNodeTypeName)) {
                continue;
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator, node.properties.bytes.View(),
                catalog.Catalog().Find(node.type)->propertiesSchema());
            if (!reader) {
                return false;
            }

            const auto text = reader.Value().ReadText("inputName");
            const auto type = reader.Value().ReadInteger("inputType", -1);
            const auto used = reader.Value().ReadInteger(
                "blendInputRelevance", static_cast<int64>(BlendInputRelevance::General));
            const auto preview = reader.Value().ReadBool("usePreviewValueAsDefault", false);
            const auto id = reader.Value().ReadGuid("id", Guid{});
            if (text && text.Value() == name) {
                return type &&
                       type.Value() == static_cast<int64>(FunctionInputType::MaterialAttributes) &&
                       used && used.Value() == static_cast<int64>(relevance) && preview &&
                       preview.Value() && id && !(id.Value() == Guid{}) &&
                       PlaceOf(node.id) == position;
            }
        }

        return false;
    }

    // 편집기 그래프 세션이 같은 검사로 연다.
    bool Opens() noexcept {
        nodegraph::SeededGraphIdSource ids(1, Guid{1, 1});
        nodegraph::GraphMutator mutator(document, layout, catalog.Registry(), ids);
        return mutator.Initialize().IsOk();
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    MaterialCookCatalog catalog;
    nodegraph::GraphDocument document;
    nodegraph::GraphDocumentLayout layout;
};

} // namespace

TEST(MaterialFunctionCreate_General) {
    FunctionCreateBench bench;
    REQUIRE(bench.Fill(MaterialFunctionUsage::General));
    auto domain = bench.names.TryIntern(material::MaterialFunctionDomainName);
    CHECK(domain && bench.document.domain == domain.Value());
    REQUIRE(bench.document.graphs[0].nodes.Size() == 1);
    const nodegraph::GraphNode& output = bench.document.graphs[0].nodes[0];
    CHECK(bench.IsType(output, material::MaterialFunctionOutputNodeTypeName));
    CHECK(bench.PlaceOf(output.id) == Vec2(200.0f, 300.0f));
    CHECK(bench.Opens());

    // 빈 문서가 아니면 손대지 않는다.
    CHECK(FillNewMaterialFunctionGraph(bench.catalog, MaterialFunctionUsage::Layer, bench.document,
                                       bench.layout)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.document.graphs[0].nodes.Size() == 1);
}

TEST(MaterialFunctionCreate_Layer) {
    FunctionCreateBench bench;
    REQUIRE(bench.Fill(MaterialFunctionUsage::Layer));
    CHECK(bench.document.graphs[0].nodes.Size() == 2);
    CHECK(bench.Count(material::MaterialLayerOutputNodeTypeName) == 1);
    CHECK(bench.HasLayerInput("Material Attributes", {-350.0f, 300.0f},
                              BlendInputRelevance::General));
    CHECK(bench.document.graphs[0].edges.IsEmpty() && bench.Opens());
}

TEST(MaterialFunctionCreate_LayerBlend) {
    FunctionCreateBench bench;
    REQUIRE(bench.Fill(MaterialFunctionUsage::LayerBlend));
    CHECK(bench.document.graphs[0].nodes.Size() == 3);
    CHECK(bench.Count(material::MaterialLayerOutputNodeTypeName) == 1);
    CHECK(bench.HasLayerInput("Top Layer", {-300.0f, 400.0f}, BlendInputRelevance::Top));
    CHECK(bench.HasLayerInput("Bottom Layer", {-300.0f, 200.0f}, BlendInputRelevance::Bottom));
    CHECK(bench.document.graphs[0].edges.IsEmpty() && bench.Opens());
}

} // namespace material_function_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
