#include "../Private/Parameters/MaterialParameterList.h"
#include "../Private/Parameters/MaterialSameParameters.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <NodeGraph/GraphCommand.h>
#include <TestSupport/Test.h>

// 이름이 같은 파라미터 노드를 하나로 고치는 시험이다(Docs/Design/MaterialEditor 13.5절 MED71): 값과
// 묶음이 함께 바뀜, 접은 그래프, 종류가 다른 노드, 이름을 바꿀 때의 id, 설명.
#if ROCKS_WITH_EDITOR_DATA

namespace material_same_parameters_tests_file {

using namespace material_graph_tools_test;
using editor::CollectMaterialParameters;
using editor::GraphNodeDescriptionEdit;
using editor::GraphNodePlace;
using editor::MatchSameMaterialParameters;
using editor::MaterialParameterEntry;
using rocks::material::MaterialParameterMetadata;

namespace {

constexpr StringView ScalarType = "Material.ScalarParameter";
constexpr StringView VectorType = "Material.VectorParameter";
constexpr StringView CurveType = "Material.CurveAtlasRowParameter";
constexpr Guid FirstScalar = ToolNode(1);
constexpr Guid SecondScalar = ToolNode(2);
constexpr Guid InnerScalar = ToolNode(3);
constexpr Guid OtherScalar = ToolNode(4);
constexpr Guid SameNameVector = ToolNode(5);
constexpr Guid SameNameCurve = ToolNode(6);
constexpr Guid LooseScalar = ToolNode(7);
constexpr Guid RoughId{0x5341, 1};
constexpr Guid MetalId{0x5341, 2};
constexpr Guid TintId{0x5341, 3};
constexpr int32 DefaultPriority = 32;

struct ScalarSpec {
    StringView name{};
    Guid id{};
    float value = 0;
    StringView group{};
    int32 priority = DefaultPriority;
    float sliderMax = 1;
};

struct SameParametersBench : GraphToolsBench {
    SameParametersBench() noexcept : edits(nodes.env.allocator), descriptions(nodes.env.allocator) {
        // Roughness 셋(하나는 접은 그래프 안, 하나는 대소문자만 다름)과 종류가 다른 같은 이름 둘,
        // 다른 파라미터 하나, 이름이 빈 것 하나다.
        ok = ok && AddCollapsed(InnerGraph, ToolNode(20), ToolNode(21), ToolNode(22)) &&
             AddScalar(0, FirstScalar, {.name = "Roughness", .id = RoughId, .value = 0.5f}) &&
             AddScalar(0, SecondScalar,
                       {.name = "roughness", .id = RoughId, .value = 0.5f, .sliderMax = 8}) &&
             AddScalar(1, InnerScalar, {.name = "Roughness", .id = RoughId, .value = 0.5f}) &&
             AddScalar(0, OtherScalar,
                       {.name = "Metallic", .id = MetalId, .value = 0.25f, .group = "Metal"}) &&
             AddScalar(0, LooseScalar, {.id = Guid{0x5341, 9}}) &&
             AddNamed(SameNameVector, VectorType, TintId) &&
             AddNamed(SameNameCurve, CurveType, RoughId) && Open();
    }

    Array<uint8> Scalar(const ScalarSpec& spec) noexcept {
        NodePropertyWriter writer(nodes.env.allocator, Schema(ScalarType));
        const bool isWritten = writer.WriteText("parameterName", spec.name) &&
                               writer.WriteGuid("parameterId", spec.id) &&
                               writer.WriteFloat("defaultValue", spec.value) &&
                               writer.WriteText("group", spec.group) &&
                               writer.WriteInteger("sortPriority", spec.priority) &&
                               writer.WriteFloat("sliderMax", spec.sliderMax);
        auto bytes =
            isWritten ? writer.Finish() : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(nodes.env.allocator);
    }

    bool AddScalar(usize graph, Guid id, const ScalarSpec& spec) noexcept {
        return Add(graph, id, nodes.Intern(ScalarType), Scalar(spec).View());
    }

    // 이름이 Roughness인 type 노드다.
    bool AddNamed(Guid id, StringView type, Guid parameter) noexcept {
        NodePropertyWriter writer(nodes.env.allocator, Schema(type));
        auto bytes = writer.WriteText("parameterName", "Roughness") &&
                             writer.WriteGuid("parameterId", parameter)
                         ? writer.Finish()
                         : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && Add(0, id, nodes.Intern(type), bytes.Value().View());
    }

    const TypeSchema& Schema(StringView type) noexcept {
        return nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
    }

    bool Ask(Guid node, const ScalarSpec& spec, Guid graph = NodeAssetsGraph) noexcept {
        GraphNodePropertyEdit edit(nodes.env.allocator);
        edit.place = {.graph = graph, .node = node};
        edit.properties = Scalar(spec);
        return edits.TryPushBack(Move(edit)).IsOk();
    }

    // 모은 편집을 맞춘다.
    bool Match() noexcept {
        auto read = model->Read();
        if (!read) {
            return false;
        }

        GraphCommandList before(nodes.env.allocator);
        GraphCommandList after(nodes.env.allocator);
        GraphNodePropertyChange change{.view = read.Value().View(),
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = before,
                                       .after = after};
        return MatchSameMaterialParameters(nodes.env.allocator, nodes.catalog.Catalog(), nodes.ids,
                                           change)
            .IsOk();
    }

    const GraphNodePropertyEdit* EditOf(Guid node) const noexcept {
        for (const GraphNodePropertyEdit& edit : edits) {
            if (edit.place.node == node) {
                return &edit;
            }
        }

        return nullptr;
    }

    struct Seen {
        Guid id{};
        double value = -1;
        int64 priority = -1;
        double sliderMax = -1;
        bool groupMatches = false;
    };

    // 고친 node의 값이다(고치지 않은 노드면 빈 값).
    Seen Look(Guid node, StringView group = {}) noexcept {
        Seen seen;
        const GraphNodePropertyEdit* edit = EditOf(node);
        if (edit == nullptr) {
            return seen;
        }

        auto reader = NodePropertyReader::Open(nodes.env.allocator, edit->properties.View(),
                                               Schema(ScalarType));
        CHECK(reader);
        if (!reader) {
            return seen;
        }

        auto id = reader.Value().ReadGuid("parameterId", Guid{});
        auto value = reader.Value().ReadFloat("defaultValue", 0.0f);
        auto priority = reader.Value().ReadInteger("sortPriority", DefaultPriority);
        auto slider = reader.Value().ReadFloat("sliderMax", 0.0f);
        auto text = reader.Value().ReadText("group");
        CHECK(id && value && priority && slider);
        if (id && value && priority && slider) {
            seen.id = id.Value();
            seen.value = value.Value();
            seen.priority = priority.Value();
            seen.sliderMax = slider.Value();
        }

        seen.groupMatches = text ? text.Value() == group : group.IsEmpty();
        return seen;
    }

    Array<GraphNodePropertyEdit> edits;
    Array<GraphNodeDescriptionEdit> descriptions;
};

} // namespace

// 모든 그래프의 파라미터 노드를 문서 순서로 읽는다. 다른 노드는 빠진다.
TEST(MaterialSameParameters_ListsParameters) {
    SameParametersBench bench;
    REQUIRE(bench.ok);
    auto read = bench.model->Read();
    REQUIRE(read.IsOk());
    Array<MaterialParameterEntry> listed(bench.nodes.env.allocator);
    REQUIRE(CollectMaterialParameters(bench.nodes.env.allocator, read.Value().View(),
                                      bench.nodes.catalog.Catalog(), listed));
    CHECK(listed.Size() == 7u);
    usize inner = 0;
    for (const MaterialParameterEntry& entry : listed) {
        inner += entry.place.graph == InnerGraph ? 1 : 0;
        if (entry.place.node == OtherScalar) {
            CHECK(entry.name.View() == StringView("Metallic"));
            CHECK(entry.group.View() == StringView("Metal"));
            CHECK(entry.parameterId == MetalId && entry.sortPriority == DefaultPriority);
        }
    }

    CHECK(inner == 1u);
    CHECK(editor::SameMaterialParameterName("Roughness", "ROUGHNESS"));
    CHECK(!editor::SameMaterialParameterName("Roughness", "Metallic"));
    CHECK(!editor::SameMaterialParameterName("", ""));
}

// 값·묶음·순서가 같은 이름의 Scalar 모두(접은 그래프 안까지)에 간다. 슬라이더 범위는 노드의
// 것이다. 종류나 값의 필드가 다른 노드와 다른 이름은 그대로다.
TEST(MaterialSameParameters_SpreadsValues) {
    SameParametersBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Ask(
        FirstScalar,
        {.name = "Roughness", .id = RoughId, .value = 0.75f, .group = "Surface", .priority = 4}));
    REQUIRE(bench.Match());
    CHECK(bench.edits.Size() == 3u);
    for (const Guid node : {FirstScalar, SecondScalar, InnerScalar}) {
        const auto seen = bench.Look(node, "Surface");
        CHECK(seen.id == RoughId && seen.value == 0.75 && seen.priority == 4 && seen.groupMatches);
    }

    CHECK(bench.Look(SecondScalar).sliderMax == 8.0);
    REQUIRE(bench.EditOf(InnerScalar) != nullptr);
    CHECK(bench.EditOf(InnerScalar)->place.graph == InnerGraph);
}

// 함께 고치는 노드에는 다른 노드의 값을 덮지 않는다. 이름이 빈 파라미터는 퍼지지 않는다.
TEST(MaterialSameParameters_KeepsAskedEdits) {
    SameParametersBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Ask(FirstScalar, {.name = "Roughness", .id = RoughId, .value = 0.1f}));
    REQUIRE(bench.Ask(SecondScalar, {.name = "roughness", .id = RoughId, .value = 0.2f}));
    REQUIRE(bench.Match());
    CHECK(bench.edits.Size() == 3u);
    CHECK(bench.Look(FirstScalar).value == static_cast<double>(0.1f));
    CHECK(bench.Look(SecondScalar).value == static_cast<double>(0.2f));

    bench.edits.Clear();
    REQUIRE(bench.Ask(LooseScalar, {.id = Guid{0x5341, 9}, .value = 1}));
    REQUIRE(bench.Match());
    CHECK(bench.edits.Size() == 1u);
}

// 있는 파라미터의 이름으로 바꾸면 그 id와 값을 따른다. 새 이름이면 옛 id를 쓰는 노드가 남아 있을
// 때만 새 id를 받고 값은 그대로다.
TEST(MaterialSameParameters_Rename) {
    SameParametersBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Ask(FirstScalar, {.name = "metallic", .id = RoughId, .value = 0.5f}));
    REQUIRE(bench.Match());
    CHECK(bench.edits.Size() == 1u);
    auto seen = bench.Look(FirstScalar, "Metal");
    CHECK(seen.id == MetalId && seen.value == 0.25 && seen.groupMatches);

    bench.edits.Clear();
    REQUIRE(bench.Ask(FirstScalar, {.name = "Gloss", .id = RoughId, .value = 0.5f}));
    REQUIRE(bench.Match());
    seen = bench.Look(FirstScalar);
    CHECK(bench.edits.Size() == 1u && seen.value == 0.5);
    CHECK(seen.id != RoughId && seen.id != Guid{});

    // 혼자 쓰던 id는 그대로다.
    bench.edits.Clear();
    REQUIRE(bench.Ask(OtherScalar, {.name = "Gloss", .id = MetalId, .value = 0.25f}));
    REQUIRE(bench.Match());
    CHECK(bench.Look(OtherScalar).id == MetalId);
}

// 여러 노드의 이름을 한꺼번에 새 이름으로 바꾸면 모두 첫 노드의 파라미터가 된다.
TEST(MaterialSameParameters_RenameTogether) {
    SameParametersBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Ask(OtherScalar, {.name = "Gloss", .id = MetalId, .value = 0.25f}));
    REQUIRE(bench.Ask(FirstScalar, {.name = "Gloss", .id = RoughId, .value = 0.5f}));
    REQUIRE(bench.Match());
    CHECK(bench.edits.Size() == 2u);
    CHECK(bench.Look(OtherScalar).id == MetalId);
    const auto seen = bench.Look(FirstScalar);
    CHECK(seen.id == MetalId && seen.value == 0.25);
}

// 설명도 같은 파라미터의 노드 모두에 간다. 다른 종류의 노드에는 가지 않는다.
TEST(MaterialSameParameters_Descriptions) {
    SameParametersBench bench;
    REQUIRE(bench.ok);
    GraphNodeDescriptionEdit edit(bench.nodes.env.allocator);
    edit.place = {.graph = InnerGraph, .node = InnerScalar};
    REQUIRE(edit.description.TryAssign("How rough"));
    REQUIRE(bench.descriptions.TryPushBack(Move(edit)));
    REQUIRE(bench.Match());
    CHECK(bench.edits.IsEmpty());
    REQUIRE(bench.descriptions.Size() == 3u);
    for (const GraphNodeDescriptionEdit& added : bench.descriptions) {
        CHECK(added.description.View() == StringView("How rough"));
        CHECK(added.place.node == FirstScalar || added.place.node == SecondScalar ||
              added.place.node == InnerScalar);
    }
}

} // namespace material_same_parameters_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
