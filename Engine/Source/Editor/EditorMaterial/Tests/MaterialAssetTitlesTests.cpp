#include "../Private/NodeTitles/MaterialAssetTitles.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialAggregate.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AggregateProperties.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <TestSupport/Test.h>

// 노드 제목에 넣는 에셋 이름의 시험이다(Docs/Design/MaterialEditor 13.6절 MED78): 함수의 노출
// 이름과 에셋 이름, 컬렉션 이름, 결과 노드의 머티리얼 이름, 모르는 에셋.
#if ROCKS_WITH_EDITOR_DATA

namespace material_asset_titles_tests_file {

using namespace material_node_assets_test;
using editor::MaterialAssetTitles;
using editor::ReadMaterialAssetName;

namespace {

constexpr uint64 CollectionId = 4320;
constexpr uint64 UnsavedFunctionId = 4321;
constexpr uint64 AggregateId = 4322;
constexpr StringView Collection = "Material.ParameterCollectionValue";

struct TitlesBench : NodeAssetsBench {
    TitlesBench() noexcept
        : titles(env.allocator, {.index = project.index,
                                 .packages = *set,
                                 .catalog = catalog.Catalog(),
                                 .material = FixedId(NormalTextureId)}),
          title(env.allocator) {
    }

    // properties를 가진 type 노드의 제목을 읽는다.
    bool Read(StringView type, const Array<uint8>& properties) noexcept {
        GraphNode node(env.allocator);
        node.id = Guid{0x4e41, 90};
        node.type = Intern(type);
        node.typeSchemaVersion = 1;
        return node.properties.bytes.TryAppend(properties.View()) &&
               titles.Read(mutator->View(), node, title).IsOk();
    }

    // field가 asset을 가리키는 type 노드의 제목을 읽는다.
    bool ReadChosen(StringView type, StringView field, uint64 asset) noexcept {
        Array<uint8> properties(env.allocator);
        const Array<uint8> empty = Record(type);
        return WithReference(Intern(type), empty.View(), field, FixedId(asset), properties) &&
               Read(type, properties);
    }

    bool Is(StringView name, StringView details) const noexcept {
        return title.name.View() == name && title.details.View() == details;
    }

    MaterialAssetTitles titles;
    GraphNodeTitle title;
};

} // namespace

// 함수 호출은 함수의 이름이고, 노출 이름이 있으면 그 이름이다. 모르는 함수는 노드 종류의 이름이다.
TEST(MaterialAssetTitles_Functions) {
    TitlesBench bench;
    REQUIRE(bench.ok);
    constexpr StringView Call = "Material.FunctionCall";
    REQUIRE(bench.ReadChosen(Call, "materialFunction", FirstFunctionId));
    CHECK(bench.Is("MF_First", {}));
    REQUIRE(bench.ReadChosen(Call, "materialFunction", FunctionInstanceId));
    CHECK(bench.Is("MFI_Second", {}));
    REQUIRE(bench.ReadChosen(Call, "materialFunction", AbsentAssetId));
    CHECK(bench.Is("Function Call", {}));
    REQUIRE(bench.Read(Call, bench.Record(Call)));
    CHECK(bench.Is("Unspecified Function", {}));

    // 저장하면 색인이 바뀌어 번호가 달라진다.
    const uint64 before = bench.titles.Revision();
    REQUIRE(bench.ExposeFunction(FirstFunctionId, "Blend Layers"));
    CHECK(bench.titles.Revision() != before);
    REQUIRE(bench.ReadChosen(Call, "materialFunction", FirstFunctionId));
    CHECK(bench.Is("Blend Layers", {}));
    // 여러 줄이면 첫 줄만 이름이다.
    REQUIRE(bench.ExposeFunction(FirstFunctionId, "Blend\nTwo layers"));
    REQUIRE(bench.ReadChosen(Call, "materialFunction", FirstFunctionId));
    CHECK(bench.Is("Blend", "Two layers"));
}

// 보이는 에셋은 하나씩이고, 노출 이름을 바꾸면 그 이름만 달라진다.
TEST(MaterialAssetTitles_CollectsNames) {
    TitlesBench bench;
    REQUIRE(bench.ok);
    Array<MaterialAssetTitles::ShownName> names(bench.env.allocator);
    // 시험 문서의 호출 노드 둘은 모두 MF_First를 부른다.
    REQUIRE(bench.titles.CollectNames(bench.mutator->View(), names));
    REQUIRE(names.Size() == 1);
    CHECK(names[0].asset == FixedId(FirstFunctionId));
    CHECK(names[0].name.View() == "MF_First");
    REQUIRE(bench.ExposeFunction(FirstFunctionId, "Blend"));
    REQUIRE(bench.titles.CollectNames(bench.mutator->View(), names));
    REQUIRE(names.Size() == 1);
    CHECK(names[0].name.View() == "Blend");
}

// 사용자 aggregate는 그 에셋의 이름이다. 엔진 aggregate면 고른 에셋을 쓰지 않는다.
TEST(MaterialAssetTitles_Aggregates) {
    TitlesBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.MakeAsset<MaterialAggregate>("MA_Coat", AggregateId));
    constexpr StringView Aggregate = "Material.Aggregate";
    REQUIRE(bench.ReadChosen(Aggregate, "userAggregate", AggregateId));
    CHECK(bench.Is("Aggregate", {}));

    const TypeSchema& schema =
        bench.catalog.Catalog().Find(bench.Intern(Aggregate))->propertiesSchema();
    NodePropertyWriter writer(bench.env.allocator, schema);
    REQUIRE(writer.WriteEnum("kind", material::AggregateKind::UserDefined));
    auto user = writer.Finish();
    REQUIRE(user);
    REQUIRE(bench.Read(Aggregate, user.Value()));
    CHECK(bench.Is("Aggregate", {}));
    Array<uint8> chosen(bench.env.allocator);
    REQUIRE(bench.WithReference(bench.Intern(Aggregate), user.Value().View(), "userAggregate",
                                FixedId(AggregateId), chosen));
    REQUIRE(bench.Read(Aggregate, chosen));
    CHECK(bench.Is("MA_Coat", {}));
}

// 컬렉션의 이름은 설명의 첫 줄이고 종류의 이름이 그 아래다.
TEST(MaterialAssetTitles_Collections) {
    TitlesBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.MakeAsset<ParameterCollection>("MPC_Wind", CollectionId));
    // 파라미터를 고르지 않았으면 종류의 이름이 제목이다.
    REQUIRE(bench.ReadChosen(Collection, "collection", CollectionId));
    CHECK(bench.Is("Parameter Collection Value", "MPC_Wind"));

    const TypeSchema& schema =
        bench.catalog.Catalog().Find(bench.Intern(Collection))->propertiesSchema();
    NodePropertyWriter writer(bench.env.allocator, schema);
    REQUIRE(writer.WriteText("parameterName", "Strength"));
    auto named = writer.Finish();
    REQUIRE(named);
    Array<uint8> chosen(bench.env.allocator);
    REQUIRE(bench.WithReference(bench.Intern(Collection), named.Value().View(), "collection",
                                FixedId(CollectionId), chosen));
    REQUIRE(bench.Read(Collection, chosen));
    CHECK(bench.Is("'Strength'", "MPC_Wind\nParameter Collection Value"));

    REQUIRE(bench.ReadChosen(Collection, "collection", AbsentAssetId));
    CHECK(bench.Is("Parameter Collection Value", {}));
    REQUIRE(bench.Read(Collection, bench.Record(Collection)));
    CHECK(bench.Is("Parameter Collection Value", {}));
}

// 결과 노드는 그래프를 가진 에셋의 이름이다. 다른 노드는 문서의 제목 그대로다.
TEST(MaterialAssetTitles_OtherNodes) {
    TitlesBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Read(material::MaterialOutputNodeTypeName, Array<uint8>(bench.env.allocator)));
    CHECK(bench.Is("T_Normal", {}));
    REQUIRE(bench.Read("Material.Constant", bench.Record("Material.Constant")));
    CHECK(bench.Is("0", {}));
}

// 저장하지 않은 새 에셋은 연 패키지의 이름이다. 둘 다 모르면 out을 건드리지 않는다.
TEST(MaterialAssetTitles_AssetName) {
    NodeAssetsBench bench;
    REQUIRE(bench.ok);
    auto path = ParseLogicalPath(bench.env.allocator, "/Game/Nodes/MF_Unsaved");
    REQUIRE(path);
    REQUIRE(bench.set->Create(path.Value(), GeneratedType<MaterialFunction>::Id(),
                              FixedId(UnsavedFunctionId)));
    String name(bench.env.allocator);
    const auto read = [&](uint64 asset) noexcept {
        return ReadMaterialAssetName(bench.env.allocator, bench.project.index, *bench.set,
                                     FixedId(asset), name);
    };
    auto unsaved = read(UnsavedFunctionId);
    REQUIRE(unsaved);
    CHECK(unsaved.Value() && name.View() == "MF_Unsaved");
    auto saved = read(MaskTextureId);
    REQUIRE(saved);
    CHECK(saved.Value() && name.View() == "T_Mask");
    auto absent = read(AbsentAssetId);
    REQUIRE(absent);
    CHECK(!absent.Value() && name.View() == "T_Mask");
}

} // namespace material_asset_titles_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
