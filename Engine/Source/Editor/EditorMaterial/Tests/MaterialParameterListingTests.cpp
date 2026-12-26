#include "../Private/Parameters/MaterialNodeTitleColors.h"
#include "../Private/Parameters/MaterialParameterGroups.h"
#include "../Private/Parameters/MaterialParameterList.h"
#include "../Private/Parameters/MaterialParameterListing.h"
#include "MaterialGraphToolsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <Object/AssetId.h>
#include <TestSupport/Test.h>

// Parameters 탭의 줄, 묶음 이름 제안, 겹친 파라미터의 제목색 시험이다(Docs/Design/MaterialEditor
// 13.5절 MED72–MED74).
#if ROCKS_WITH_EDITOR_DATA

namespace material_parameter_listing_tests_file {

using namespace material_graph_tools_test;
using editor::ListMaterialParameters;
using editor::MaterialNodeTitleColors;
using editor::MaterialParameterGroups;
using editor::MaterialParameterRow;
using editor::MaterialParameterValueField;

namespace {

constexpr StringView ScalarType = "Material.ScalarParameter";
constexpr StringView VectorType = "Material.VectorParameter";
constexpr int32 DefaultPriority = 32;
constexpr LinearColor RepeatedTitle{0.0f, 1.0f, 1.0f, 1.0f};
constexpr Guid RoughA = ToolNode(1);
constexpr Guid RoughB = ToolNode(2);
constexpr Guid RoughInside = ToolNode(3);
constexpr Guid RoughVector = ToolNode(4);
constexpr Guid Alpha = ToolNode(5);
constexpr Guid Early = ToolNode(6);
constexpr Guid Tint = ToolNode(7);
constexpr Guid GlobalNamed = ToolNode(8);
constexpr Guid Unnamed = ToolNode(9);
constexpr Guid OtherUnnamed = ToolNode(10);
constexpr Guid Primitive = ToolNode(11);

struct ParameterSpec {
    StringView name{};
    StringView group{};
    int32 priority = DefaultPriority;
    bool usesPrimitiveData = false;
};

struct ListingBench : GraphToolsBench {
    bool AddParameter(usize graph, Guid id, StringView type, const ParameterSpec& spec) noexcept {
        NodePropertyWriter writer(nodes.env.allocator, Schema(type));
        const bool isWritten =
            writer.WriteText("parameterName", spec.name) && writer.WriteGuid("parameterId", id) &&
            writer.WriteText("group", spec.group) &&
            writer.WriteInteger("sortPriority", spec.priority) &&
            (!spec.usesPrimitiveData || writer.WriteBool("useCustomPrimitiveData", true));
        auto bytes =
            isWritten ? writer.Finish() : Result<Array<uint8>>::Failure(ErrorCode::InvalidArgument);
        return bytes && Add(graph, id, nodes.Intern(type), bytes.Value().View());
    }

    const TypeSchema& Schema(StringView type) noexcept {
        return nodes.catalog.Catalog().Find(nodes.Intern(type))->propertiesSchema();
    }

    // 지금 문서의 줄이다. groupOrder는 머티리얼이 적은 묶음의 차례다.
    Array<MaterialParameterRow> Rows(Span<const String> groupOrder = {}) noexcept {
        Array<MaterialParameterRow> rows(nodes.env.allocator);
        auto read = model->Read();
        CHECK(read && ListMaterialParameters(nodes.env.allocator, read.Value().View(),
                                             read.Value().Layout(), nodes.catalog.Catalog(),
                                             groupOrder, rows));
        return rows;
    }

    // colors를 지금 문서로 맞추고 바뀌었는지 준다.
    bool Update(MaterialNodeTitleColors& colors) noexcept {
        auto read = model->Read();
        CHECK(read);
        auto changed = read ? colors.Update(read.Value().View(), nodes.catalog.Catalog())
                            : Result<bool>::Failure(read.Error());
        CHECK(changed);
        return changed && changed.Value();
    }

    StringView ValueField(StringView type) noexcept {
        return MaterialParameterValueField(*nodes.catalog.Catalog().Find(nodes.Intern(type)));
    }
};

} // namespace

// 이름 없는 묶음("Global"도 그것이다)이 먼저이고, 나머지는 이름 순이다. 묶음 안은 순서와 이름
// 순이다. 이름과 종류가 같은 노드는 한 줄이고, 이름이 빈 노드는 하나씩이다.
TEST(MaterialParameterListing_OrderAndGroups) {
    ListingBench bench;
    REQUIRE(bench.AddCollapsed(InnerGraph, ToolNode(20), ToolNode(21), ToolNode(22)));
    REQUIRE(bench.AddParameter(0, Tint, VectorType, {.name = "Tint", .group = "surface"}));
    REQUIRE(bench.AddParameter(0, Early, ScalarType,
                               {.name = "Zeta", .group = "Surface", .priority = 1}));
    REQUIRE(bench.AddParameter(0, Alpha, ScalarType, {.name = "Alpha", .group = "Detail"}));
    REQUIRE(bench.AddParameter(0, RoughA, ScalarType, {.name = "Roughness"}));
    REQUIRE(bench.AddParameter(0, RoughB, ScalarType, {.name = "roughness"}));
    REQUIRE(bench.AddParameter(1, RoughInside, ScalarType, {.name = "Roughness"}));
    REQUIRE(bench.AddParameter(0, GlobalNamed, ScalarType, {.name = "Gloss", .group = "Global"}));
    REQUIRE(bench.AddParameter(0, Primitive, ScalarType,
                               {.name = "PerObject", .usesPrimitiveData = true}));
    REQUIRE(bench.Open());

    const Array<MaterialParameterRow> rows = bench.Rows();
    // 이름이 같은 노드 가운데서는 먼저 놓인 그래프(id의 차례)의 것이 대표다.
    const Guid expected[] = {GlobalNamed, RoughInside, Alpha, Early, Tint};
    REQUIRE(rows.Size() == 5u);
    for (usize index = 0; index < rows.Size(); ++index) {
        CHECK(rows[index].place.node == expected[index]);
    }

    CHECK(rows[0].group.IsEmpty() && rows[1].group.IsEmpty());
    CHECK(rows[2].group.View() == StringView("Detail"));
    CHECK(rows[3].group.View() == StringView("Surface") && rows[3].sortPriority == 1);
    CHECK(editor::SameMaterialParameterGroup(rows[3].group.View(), rows[4].group.View()));
    CHECK(editor::SameMaterialParameterRows(rows.View(), bench.Rows().View()));
    CHECK(!editor::SameMaterialParameterRows(rows.View(), rows.View().Left(4)));
}

// 머티리얼이 적은 묶음이 적은 차례로 앞이다. 이름 없는 묶음은 그래도 맨 앞이고, 적지 않은 묶음은
// 이름 순으로 맨 뒤다.
TEST(MaterialParameterListing_GroupOrder) {
    ListingBench bench;
    REQUIRE(bench.AddParameter(0, Tint, VectorType, {.name = "Tint", .group = "Surface"}));
    REQUIRE(bench.AddParameter(0, Alpha, ScalarType, {.name = "Alpha", .group = "Detail"}));
    REQUIRE(bench.AddParameter(0, Early, ScalarType, {.name = "Early", .group = "Aged"}));
    REQUIRE(bench.AddParameter(0, RoughA, ScalarType, {.name = "Roughness"}));
    REQUIRE(bench.Open());
    Array<String> order(bench.nodes.env.allocator);
    for (const StringView name : {StringView("surface"), StringView("Detail")}) {
        String copy(bench.nodes.env.allocator);
        REQUIRE(copy.TryAssign(name) && order.TryPushBack(Move(copy)));
    }

    const Array<MaterialParameterRow> rows = bench.Rows(order.View());
    const Guid expected[] = {RoughA, Tint, Alpha, Early};
    REQUIRE(rows.Size() == 4u);
    for (usize index = 0; index < rows.Size(); ++index) {
        CHECK(rows[index].place.node == expected[index]);
    }

    CHECK(!editor::SameMaterialParameterRows(rows.View(), bench.Rows().View()));
}

// 종류가 다르면 이름이 같아도 따로 한 줄이다. 이름이 빈 노드는 노드마다 한 줄이다.
TEST(MaterialParameterListing_TypesAndUnnamed) {
    ListingBench bench;
    REQUIRE(bench.AddParameter(0, RoughA, ScalarType, {.name = "Roughness"}));
    REQUIRE(bench.AddParameter(0, RoughVector, VectorType, {.name = "Roughness"}));
    REQUIRE(bench.AddParameter(0, Unnamed, ScalarType, {}));
    REQUIRE(bench.AddParameter(0, OtherUnnamed, ScalarType, {}));
    REQUIRE(bench.Open());
    const Array<MaterialParameterRow> rows = bench.Rows();
    REQUIRE(rows.Size() == 4u);
    CHECK(rows[0].name.IsEmpty() && rows[1].name.IsEmpty());
    CHECK(rows[2].place.node == RoughA && rows[3].place.node == RoughVector);
}

// 종류마다 값을 대표하는 필드다. Static Component Mask는 체크 넷이라 대표가 없다.
TEST(MaterialParameterListing_ValueFields) {
    ListingBench bench;
    CHECK(bench.ValueField(ScalarType) == StringView("defaultValue"));
    CHECK(bench.ValueField(VectorType) == StringView("defaultValue"));
    CHECK(bench.ValueField("Material.StaticSwitchParameter") == StringView("defaultValue"));
    CHECK(bench.ValueField("Material.TextureSampleParameter2D") == StringView("texture"));
    CHECK(bench.ValueField("Material.StaticComponentMaskParameter").IsEmpty());
}

// 분류 이름은 여러 바이트 글자를 가르지 않고, 분류 경로와 저장 이름을 가르는 글자만 바꾼다.
TEST(MaterialParameterListing_CategoryNames) {
    SystemAllocator allocator;
    const auto matches = [&allocator](StringView group, StringView expected) noexcept {
        StringBuilder<> shown(allocator);
        StringBuilder<> prefix(allocator);
        return editor::AppendMaterialParameterCategory(shown, AssetId{}, group) &&
               editor::AppendMaterialParameterCategory(prefix, AssetId{}, {}) &&
               shown.View().SliceBytes(0, prefix.View().ByteCount()) == prefix.View() &&
               shown.View().SliceBytes(prefix.View().ByteCount(),
                                       shown.View().ByteCount() - prefix.View().ByteCount()) ==
                   expected;
    };
    CHECK(matches("Surface", "Surface"));
    CHECK(matches("표면", "표면"));
    CHECK(matches("표면|색/밝기 50%", "표면%7C색%2F밝기 50%25"));
    CHECK(matches("|/", "%7C%2F"));
}

// group 필드에만 그 머티리얼의 묶음 이름을 이름 순으로 제안한다. 대소문자만 다른 이름은 하나다.
TEST(MaterialParameterGroups_ListsNames) {
    ListingBench bench;
    REQUIRE(bench.AddCollapsed(InnerGraph, ToolNode(20), ToolNode(21), ToolNode(22)));
    REQUIRE(bench.AddParameter(0, Tint, VectorType, {.name = "Tint", .group = "Surface"}));
    REQUIRE(bench.AddParameter(0, RoughA, ScalarType, {.name = "Roughness", .group = "surface"}));
    REQUIRE(bench.AddParameter(1, RoughInside, ScalarType, {.name = "Alpha", .group = "Detail"}));
    REQUIRE(bench.AddParameter(0, Unnamed, ScalarType, {}));
    REQUIRE(bench.Open());
    const MaterialParameterGroups groups(bench.nodes.env.allocator, bench.model,
                                         bench.nodes.catalog.Catalog());
    Guid group{};
    for (const StringView type : {ScalarType, VectorType}) {
        for (const FieldSchema& field : bench.Schema(type).fields) {
            const bool isGroup =
                StringView(field.name.Data(), field.name.Size()) == StringView("group");
            CHECK(groups.Offers(field.id) == isGroup);
            group = isGroup ? field.id : group;
        }
    }

    CHECK(!groups.Offers(Guid{}));
    Array<String> names(bench.nodes.env.allocator);
    REQUIRE(groups.List(group, names));
    REQUIRE(names.Size() == 2u);
    CHECK(names[0].View() == StringView("Detail"));
    // 대소문자만 다른 묶음은 하나다. 먼저 놓인 노드의 글자를 쓴다.
    CHECK(names[1].View() == StringView("surface"));
}

// 이름과 종류가 같은 파라미터 노드가 둘 이상이면 접은 그래프 안까지 색이 바뀐다. 하나가 남으면
// 돌아온다.
TEST(MaterialNodeTitleColors_RepeatedParameters) {
    ListingBench bench;
    REQUIRE(bench.AddCollapsed(InnerGraph, ToolNode(20), ToolNode(21), ToolNode(22)));
    REQUIRE(bench.AddParameter(0, RoughA, ScalarType, {.name = "Roughness"}));
    REQUIRE(bench.AddParameter(1, RoughInside, ScalarType, {.name = "ROUGHNESS"}));
    REQUIRE(bench.AddParameter(0, RoughVector, VectorType, {.name = "Roughness"}));
    REQUIRE(bench.AddParameter(0, Unnamed, ScalarType, {}));
    REQUIRE(bench.AddParameter(0, OtherUnnamed, ScalarType, {}));
    REQUIRE(bench.Open());
    MaterialNodeTitleColors colors(bench.nodes.env.allocator);
    CHECK(bench.Update(colors));
    CHECK(!bench.Update(colors));
    for (const Guid node : {RoughA, RoughInside}) {
        const Optional<LinearColor> color = colors.Find(node);
        REQUIRE(color.HasValue());
        CHECK(*color == RepeatedTitle);
    }

    for (const Guid node : {RoughVector, Unnamed, OtherUnnamed}) {
        CHECK(!colors.Find(node).HasValue());
    }

    GraphCommandList list(bench.nodes.env.allocator);
    const Guid removed[] = {RoughA};
    REQUIRE(list.RemoveNodes(NodeAssetsGraph, removed));
    REQUIRE(bench.model->Execute(list, Text(Invariant("Remove"))).IsSuccess());
    CHECK(bench.Update(colors));
    CHECK(!colors.Find(RoughInside).HasValue());
}

} // namespace material_parameter_listing_tests_file

#endif
