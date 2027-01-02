// 밖으로 낸 값을 노드의 설정에 넣는 시험이다(Docs/Design/Foliage 21.9절): 형식마다 넣기, 범위
// 옮기기, 대신하는 값, 잘못된 값, 원래 문서와 상관없는 노드가 그대로인 것.
#include "PlantGraphToolsTestEnv.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <ObjectSerialization/StructRecord.h>
#include <PlantGraph/Growth/PlantGrowerSettings.generated.h>
#include <PlantGraph/Growth/PlantGrowerSettings.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.generated.h>
#include <PlantGraph/Nodes/PlantBarkSheetSettings.h>
#include <PlantGraph/Nodes/PlantExportSettings.generated.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.generated.h>
#include <PlantGraph/Nodes/PlantPointScatterSettings.h>
#include <PlantGraph/Nodes/PlantScaleSettings.generated.h>
#include <PlantGraph/Nodes/PlantScaleSettings.h>
#include <PlantGraphTools/Parameters/PlantResolvedDocument.h>

namespace rocks::test::plant_resolved_document_file {

namespace {

using namespace rocks::plant;
using namespace plant_graph_tools;

struct ResolveTest {
    explicit ResolveTest(PlantToolsEnv& environment) noexcept
        : env(environment), source(environment), parameters(environment.allocator),
          overrides(environment.allocator), problems(environment.allocator),
          resolved(environment.allocator) {
        scatter = source.Add(PlantPointScatterNode);
        seeds = source.AddAfter(scatter, PlantSeedGeneratorNode, "Seeds");
        scale = source.AddAfter(seeds, "Plant.Scale");
    }

    PlantGraphParameter& AddParameter(PlantParameterType type, double number) noexcept {
        PlantGraphParameter parameter(env.allocator);
        parameter.id = Guid{0x5041524Dull, parameters.Size() + 1};
        parameter.type = type;
        parameter.number = number;
        parameter.maximum = 100.0;
        isReady = parameters.TryPushBack(Move(parameter)).IsOk() && isReady;
        return parameters[parameters.Size() - 1];
    }

    template <class Settings>
    PlantParameterTarget& AddTarget(PlantGraphParameter& parameter, Guid node,
                                    StringView name) noexcept {
        PlantParameterTarget target(env.allocator);
        target.node = node;
        AddStep<Settings>(target, name);
        isReady = parameter.targets.TryPushBack(Move(target)).IsOk() && isReady;
        return parameter.targets[parameter.targets.Size() - 1];
    }

    // 경로 끝에 Struct의 필드 name을 더한다.
    template <class Struct>
    void AddStep(PlantParameterTarget& target, StringView name) noexcept {
        PropertyBindingSegment segment;
        for (const FieldSchema& field : GeneratedType<Struct>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                segment.field = field.id;
            }
        }

        isReady = segment.field != Guid{} && target.path.TryPushBack(segment).IsOk() && isReady;
    }

    PlantParameterOverride& AddOverride(const PlantGraphParameter& parameter,
                                        double number) noexcept {
        PlantParameterOverride value(env.allocator);
        value.id = parameter.id;
        value.type = parameter.type;
        value.number = number;
        isReady = overrides.TryPushBack(Move(value)).IsOk() && isReady;
        return overrides[overrides.Size() - 1];
    }

    Result<void> Build() noexcept {
        problems.Clear();
        return resolved.Build(env.nodes, env.objects, env.objects.OwnerAccess(), source.document,
                              parameters.View(), overrides.View(), problems);
    }

    const nodegraph::GraphNode* Node(Guid id) const noexcept {
        for (const nodegraph::Graph& graph : resolved.Document().graphs) {
            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (node.id == id) {
                    return &node;
                }
            }
        }

        return nullptr;
    }

    // 푼 문서의 노드 id의 설정을 settings에 읽는다.
    template <class Settings>
    bool Read(Guid id, Settings& settings) noexcept {
        const nodegraph::GraphNode* const node = Node(id);
        auto lease = env.types.AcquireValueType(GeneratedType<Settings>::Id(), TypeKind::Struct);
        return node != nullptr && lease.IsOk() &&
               LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                                node->properties.bytes.View(), lease.Value(), &settings)
                   .IsOk();
    }

    // 실패했고 문제가 이것 하나인지다.
    bool FailsWith(PlantGraphProblemKind kind, Guid node, Guid parameter) noexcept {
        auto built = Build();
        return !built && built.Error() == ErrorCode::InvalidArgument && problems.Size() == 1 &&
               problems[0].kind == kind && problems[0].node == node &&
               problems[0].parameter == parameter && resolved.Document().graphs.IsEmpty();
    }

    PlantToolsEnv& env;
    PlantTestDocument source;
    Array<PlantGraphParameter> parameters;
    Array<PlantParameterOverride> overrides;
    Array<PlantGraphProblem> problems;
    PlantResolvedDocument resolved;
    Guid scatter;
    Guid seeds;
    Guid scale;
    bool isReady = true;
};

} // namespace

// 값이 형식마다 필드에 들어가고, 같은 노드의 다른 값과 원래 문서는 그대로다.
TEST(PlantResolvedDocument_WritesEveryType) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    ResolveTest test(env);
    test.source.SetInteger<PlantPointScatterSettings>(test.scatter, "randomSeed", 77);
    const Guid exported = test.source.AddAfter(test.scale, PlantExportNodeType, "Plant");
    const Guid bark = test.source.Add(PlantBarkSheetNodeType);
    const Guid grower = test.source.Add("Plant.Grower");
    REQUIRE(test.parameters.TryReserve(5));
    PlantGraphParameter& size = test.AddParameter(PlantParameterType::Number, 2.5);
    (void)test.AddTarget<PlantScaleSettings>(size, test.scale, "scale");
    (void)test.AddTarget<PlantPointScatterSettings>(size, test.scatter, "radius");
    PlantGraphParameter& count = test.AddParameter(PlantParameterType::Integer, 6.0);
    (void)test.AddTarget<PlantPointScatterSettings>(count, test.scatter, "count");
    PlantGraphParameter& leaves = test.AddParameter(PlantParameterType::Toggle, 0.0);
    (void)test.AddTarget<PlantExportSettings>(leaves, exported, "exportFoliage");
    PlantGraphParameter& mesh = test.AddParameter(PlantParameterType::Mesh, 0.0);
    (void)test.AddTarget<PlantGrowerNodeSettings>(mesh, grower, "leafMesh");
    // 안쪽 묶음의 필드다.
    PlantParameterTarget& senescent =
        test.AddTarget<PlantGrowerNodeSettings>(leaves, grower, "grower");
    test.AddStep<PlantGrowerSettings>(senescent, "isSenescent");
    PlantGraphParameter& material = test.AddParameter(PlantParameterType::Material, 0.0);
    (void)test.AddTarget<PlantBarkSheetSettings>(material, bark, "material");
    const AssetId asset{Guid{3, 4}};
    const AssetId barkAsset{Guid{5, 6}};
    REQUIRE(mesh.object.TryAssign(asset, "Leaf") && material.object.TryAssign(barkAsset, "Bark"));
    REQUIRE(test.source.isReady && test.isReady);
    REQUIRE(test.Build());
    CHECK(test.problems.IsEmpty());

    PlantScaleSettings scale;
    REQUIRE(test.Read(test.scale, scale));
    CHECK(scale.scale == 2.5f);
    PlantPointScatterSettings scatter;
    REQUIRE(test.Read(test.scatter, scatter));
    CHECK(scatter.radius == 2.5f && scatter.count == 6 && scatter.randomSeed == 77);
    PlantExportSettings exporting(env.allocator);
    REQUIRE(test.Read(exported, exporting));
    CHECK(!exporting.exportFoliage && exporting.createAssembly);
    PlantGrowerNodeSettings growing(env.allocator);
    REQUIRE(test.Read(grower, growing));
    CHECK(growing.leafMesh.asset == asset && growing.leafMesh.objectPath.View() == "Leaf");
    CHECK(!growing.grower.isSenescent && growing.grower.isBranchAuxinSame);
    PlantBarkSheetSettings sheet(env.allocator);
    REQUIRE(test.Read(bark, sheet));
    CHECK(sheet.material.asset == barkAsset && sheet.material.objectPath.View() == "Bark");

    // 원래 문서와 값을 넣지 않은 노드는 그대로다.
    CHECK(test.source.Main().nodes[2].properties.bytes.IsEmpty());
    const nodegraph::GraphNode* const seeds = test.Node(test.seeds);
    REQUIRE(seeds != nullptr);
    CHECK(seeds->properties.bytes.IsEmpty());
}

// 값의 범위를 곳마다 다른 범위로 옮긴다. 거꾸로도 되고, 정수는 가장 가까운 것이다.
TEST(PlantResolvedDocument_RemapsTheRange) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    ResolveTest test(env);
    PlantGraphParameter& amount = test.AddParameter(PlantParameterType::Integer, 25.0);
    PlantParameterTarget& up = test.AddTarget<PlantScaleSettings>(amount, test.scale, "scale");
    up.isRemapped = true;
    up.atMinimum = 1.0;
    up.atMaximum = 3.0;
    PlantParameterTarget& down =
        test.AddTarget<PlantPointScatterSettings>(amount, test.scatter, "count");
    down.isRemapped = true;
    down.atMinimum = 11.0;
    down.atMaximum = 1.0;
    REQUIRE(test.isReady && test.Build());
    PlantScaleSettings scale;
    PlantPointScatterSettings scatter;
    REQUIRE(test.Read(test.scale, scale) && test.Read(test.scatter, scatter));
    CHECK(scale.scale == 1.5f);
    // 8.5는 9다.
    CHECK(scatter.count == 9);

    // 범위가 한 점이면 작은 쪽이다.
    amount.minimum = 25.0;
    amount.maximum = 25.0;
    REQUIRE(test.Build());
    REQUIRE(test.Read(test.scale, scale));
    CHECK(scale.scale == 1.0f);
}

TEST(PlantResolvedDocument_UsesTheOverride) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    ResolveTest test(env);
    PlantGraphParameter& size = test.AddParameter(PlantParameterType::Number, 2.0);
    size.minimum = 1.0;
    size.maximum = 4.0;
    (void)test.AddTarget<PlantScaleSettings>(size, test.scale, "scale");
    PlantParameterOverride& value = test.AddOverride(size, 3.0);
    REQUIRE(test.isReady && test.Build());
    PlantScaleSettings scale;
    REQUIRE(test.Read(test.scale, scale));
    CHECK(scale.scale == 3.0f && test.problems.IsEmpty());

    // 범위를 벗어나면 자르고 알린다.
    value.number = 9.0;
    REQUIRE(test.Build());
    REQUIRE(test.Read(test.scale, scale));
    CHECK(scale.scale == 4.0f && test.problems.Size() == 1);
    CHECK(test.problems[0].kind == PlantGraphProblemKind::ParameterOutOfRange &&
          test.problems[0].parameter == size.id && test.problems[0].IsWarning());

    // 형식이 바뀌었으면 그래프의 값을 쓴다.
    value.type = PlantParameterType::Integer;
    REQUIRE(test.Build());
    REQUIRE(test.Read(test.scale, scale));
    CHECK(scale.scale == 2.0f && test.problems.Size() == 1 &&
          test.problems[0].kind == PlantGraphProblemKind::ParameterTypeChanged);

    // 그래프에 없는 값은 남아 있어도 된다.
    value.type = PlantParameterType::Number;
    value.id = Guid{9, 9};
    REQUIRE(test.Build());
    REQUIRE(test.Read(test.scale, scale));
    CHECK(scale.scale == 2.0f && test.problems.IsEmpty());
}

TEST(PlantResolvedDocument_TellsWhatCannotBeSet) {
    PlantToolsEnv env;
    REQUIRE(env.isReady);
    constexpr PlantGraphProblemKind Bad = PlantGraphProblemKind::BadParameter;
    ResolveTest test(env);
    REQUIRE(test.parameters.TryReserve(2));
    PlantGraphParameter& size = test.AddParameter(PlantParameterType::Number, 2.0);
    PlantParameterTarget& target = test.AddTarget<PlantScaleSettings>(size, test.scale, "scale");
    REQUIRE(test.isReady && test.Build());

    // 없는 노드, 없는 필드, 빈 경로, 배열의 원소다.
    target.node = Guid{8, 8};
    CHECK(test.FailsWith(Bad, target.node, size.id));
    target.node = test.seeds;
    CHECK(test.FailsWith(Bad, test.seeds, size.id));
    target.node = test.scale;
    target.path[0].arrayIndex = 0;
    CHECK(test.FailsWith(Bad, test.scale, size.id));
    target.path[0].arrayIndex = PropertyBindingNoIndex;

    // 형식이 맞지 않는다.
    for (const PlantParameterType type :
         {PlantParameterType::Toggle, PlantParameterType::Mesh, PlantParameterType::Material}) {
        size.type = type;
        CHECK(test.FailsWith(Bad, test.scale, size.id));
    }

    size.type = PlantParameterType::Number;
    // 수가 아닌 값과 뒤집힌 범위다. 넣을 곳의 문제가 아니라 노드가 없다.
    size.number = platform::PlatformMath::QuietNaN<double>();
    CHECK(test.FailsWith(Bad, Guid{}, size.id));
    size.number = 2.0;
    size.minimum = 200.0;
    CHECK(test.FailsWith(Bad, Guid{}, size.id));
    size.minimum = 0.0;

    // 한 필드에 값이 둘이다.
    PlantGraphParameter& again = test.AddParameter(PlantParameterType::Number, 3.0);
    (void)test.AddTarget<PlantScaleSettings>(again, test.scale, "scale");
    CHECK(test.FailsWith(Bad, test.scale, again.id));
    again.targets.Clear();
    CHECK(test.Build().IsOk());

    // 읽을 수 없는 설정이다.
    test.source.SetRecord(test.scale, [&] {
        Array<uint8> broken(env.allocator);
        (void)broken.TryPushBack(1);
        return Result<Array<uint8>>::Success(Move(broken));
    }());
    CHECK(test.FailsWith(PlantGraphProblemKind::BadSettings, test.scale, size.id));
}

} // namespace rocks::test::plant_resolved_document_file
