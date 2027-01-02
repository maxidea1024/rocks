// 노드의 설정 필드를 밖으로 내는 시험이다(Docs/Design/Foliage 21.9절): 낼 수 있는 필드의 목록, 지금
// 값과 범위, 이름과 연결, 지운 노드의 정리.
#include "PlantGraphToolsTestEnv.h"

#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.generated.h>
#include <PlantGraph/Nodes/PlantFoliagePaletteSettings.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraphTools/Parameters/PlantParameterFields.h>
#include <PlantGraphTools/Parameters/PlantParameterList.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>

namespace rocks::test::plant_parameter_fields_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

const PlantParameterField* FindField(const Array<PlantParameterField>& fields,
                                     StringView path) noexcept {
    for (const PlantParameterField& field : fields) {
        if (field.path.View() == path) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

// 안쪽 묶음의 필드는 나오고 배열은 나오지 않는다.
TEST(PlantParameterFields_ListsWhatCanBeExposed) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    Array<PlantParameterField> grower(env.allocator);
    REQUIRE(
        ListPlantParameterFields(env.types, GeneratedType<PlantGrowerNodeSettings>::Id(), grower));
    const PlantParameterField* const senescent = FindField(grower, "grower.isSenescent");
    const PlantParameterField* const leaf = FindField(grower, "leafMesh");
    REQUIRE(senescent != nullptr && leaf != nullptr);
    CHECK(senescent->type == PlantParameterType::Toggle && senescent->segments.Size() == 2);
    CHECK(leaf->type == PlantParameterType::Mesh && leaf->segments.Size() == 1);
    CHECK(FindField(grower, "obstacles") == nullptr);

    Array<PlantParameterField> palette(env.allocator);
    REQUIRE(ListPlantParameterFields(env.types, GeneratedType<PlantFoliagePaletteSettings>::Id(),
                                     palette));
    CHECK(palette.IsEmpty());

    // 모든 노드의 설정을 훑을 수 있고, 나온 필드에는 모두 이름이 있다.
    for (const PlantNodeType& type : PlantNodeTypes()) {
        Array<PlantParameterField> fields(env.allocator);
        CHECK(ListPlantParameterFields(env.types, type.settings().id, fields));
        for (const PlantParameterField& field : fields) {
            CHECK(!field.name.IsEmpty() && !field.path.IsEmpty());
        }
    }
}

// 낸 값은 지금 값이라 결과가 바뀌지 않고, 값을 바꾸면 그 필드가 바뀐다.
TEST(PlantParameterFields_StartFromTheValueOfTheNode) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    PlantTestDocument document(env);
    const Guid scatter = document.Add(PlantPointScatterNode);
    document.SetInteger<PlantPointScatterSettings>(scatter, "count", 7);
    REQUIRE(document.isReady);
    constexpr TypeId Settings = GeneratedType<PlantPointScatterSettings>::Id();
    Array<PlantParameterField> fields(env.allocator);
    REQUIRE(ListPlantParameterFields(env.types, Settings, fields));
    const PlantParameterField* const count = FindField(fields, "count");
    REQUIRE(count != nullptr);
    Array<PlantGraphParameter> parameters(env.allocator);
    PlantGraphParameter made(env.allocator);
    REQUIRE(FillPlantParameter(env.allocator, env.objects, env.objects.OwnerAccess(), Settings,
                               document.Main().nodes[0], *count, made));
    CHECK(made.id != Guid{} && made.type == PlantParameterType::Integer && made.number == 7.0);
    CHECK(made.minimum <= 7.0 && made.maximum >= 7.0 && made.name.View() == "Count");
    REQUIRE(AddPlantParameter(parameters, Move(made)));
    PlantResolvedDocument resolved(env.allocator);
    REQUIRE(resolved.Build(env.nodes, env.objects, env.objects.OwnerAccess(), document.document,
                           parameters.View(), {}, document.problems));
    CHECK(document.problems.IsEmpty());
}

TEST(PlantParameterList_KeepsNamesAndPlacesApart) {
    SystemAllocator allocator;
    Array<PlantGraphParameter> parameters(allocator);
    PropertyBindingSegment field;
    field.field = Guid{5, 5};
    const Span<const PropertyBindingSegment> path(&field, 1);
    for (uint64 number = 1; number <= 3; ++number) {
        PlantGraphParameter parameter(allocator);
        parameter.id = Guid{1, number};
        REQUIRE(parameter.name.TryAssign("Height") &&
                AddPlantParameter(parameters, Move(parameter)));
    }

    CHECK(parameters[0].name.View() == "Height" && parameters[1].name.View() == "Height 2" &&
          parameters[2].name.View() == "Height 3");
    CHECK(RenamePlantParameter(parameters, 1, "Height").Error() == ErrorCode::AlreadyExists);
    CHECK(RenamePlantParameter(parameters, 1, "  ").Error() == ErrorCode::InvalidArgument);
    CHECK(RenamePlantParameter(parameters, 9, "Width").Error() == ErrorCode::InvalidArgument);
    CHECK(RenamePlantParameter(parameters, 1, " Width ").IsOk() &&
          parameters[1].name.View() == "Width");
    // 자기 이름은 그대로 둘 수 있다.
    CHECK(RenamePlantParameter(parameters, 1, "Width").IsOk());

    // 한 필드에는 값 하나다.
    const Guid first{2, 1};
    const Guid second{2, 2};
    CHECK(ConnectPlantParameter(parameters, Guid{1, 2}, first, path).IsOk());
    CHECK(ConnectPlantParameter(parameters, Guid{1, 3}, first, path).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(ConnectPlantParameter(parameters, Guid{9, 9}, second, path).Error() ==
          ErrorCode::NotFound);
    CHECK(ConnectPlantParameter(parameters, Guid{1, 2}, second, path).IsOk());
    const PlantParameterPlace place = FindPlantParameter(parameters.View(), second, path);
    CHECK(place.IsFound() && place.parameter == 1 && place.target == 1);

    // 문서에 남은 노드로 가는 것만 남는다.
    nodegraph::GraphDocument document(allocator);
    nodegraph::Graph graph(allocator);
    nodegraph::GraphNode node(allocator);
    node.id = second;
    REQUIRE(graph.nodes.TryPushBack(Move(node)) && document.graphs.TryPushBack(Move(graph)));
    CHECK(DropPlantParameterTargets(parameters, document));
    CHECK(!DropPlantParameterTargets(parameters, document));
    CHECK(!FindPlantParameter(parameters.View(), first, path).IsFound());
    CHECK(FindPlantParameter(parameters.View(), second, path).target == 0);
}

TEST(PlantParameterList_KnowsWhichFieldsATypeCanSet) {
    CHECK(CanSetPlantField(PlantParameterType::Number, PlantParameterType::Number));
    CHECK(CanSetPlantField(PlantParameterType::Integer, PlantParameterType::Number));
    CHECK(!CanSetPlantField(PlantParameterType::Number, PlantParameterType::Integer));
    CHECK(!CanSetPlantField(PlantParameterType::Mesh, PlantParameterType::Material));
}

} // namespace rocks::test::plant_parameter_fields_file
