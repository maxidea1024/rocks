// Subgraph가 있는 그래프를 내보내는 시험이다(Docs/Design/Foliage 21.10절).
#include "PlantBarkProject.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/Subgraph/PlantGraphPinSettings.generated.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.generated.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.h>
#include <PlantGraphExport/PlantPackageGraphs.h>
#include <PlantGraphTools/Subgraph/PlantGraphPins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>

namespace rocks::test::plant_subgraph_export {

using namespace plant;
using namespace plant_export;

namespace {

constexpr StringView GrovePath = "/Game/Trees/Grove";
constexpr StringView GroveMesh = "/Game/Trees/Grove_Mesh";
constexpr StringView TallPath = "/Game/Trees/Tall";
constexpr StringView TallMesh = "/Game/Trees/Tall_Mesh";

// 시트를 쓰는 나무를 Graph Output으로 내는 Oak와, 그것을 Subgraph로 쓰는 Grove가 있다.
struct SubgraphScene {
    explicit SubgraphScene(const char* tag) noexcept
        : project(tag), oak(project.Tree()), grove(project.Tree()) {
        sheet = project.AddSheet(oak);
        oakExport = oak.AddExport([](PlantExportSettings&) noexcept {});
        output =
            oak.document.AddAfter(oak.distributor, PlantGraphOutputNodeType, PlantGraphOutputPin);
        plant_graph_tools::SetPlantSettings<PlantGraphPinSettings>(
            oak.document, output, [](PlantGraphPinSettings& settings) noexcept {
                settings.type = PlantPinType::Mesh;
                CHECK(settings.name.TryAssign("Tree"));
            });
        project.Put(OakPath, oak);
        subgraph = AddOak("Grove");
    }

    // Oak를 쓰는 노드와 그것을 name으로 내보내는 노드를 Grove에 더한다.
    Guid AddOak(StringView name) noexcept {
        const Guid node = grove.document.Add(PlantSubgraphNodeType);
        const AssetId asset = project.Id(OakPath);
        plant_graph_tools::SetPlantSettings<PlantSubgraphSettings>(
            grove.document, node, [&](PlantSubgraphSettings& settings) noexcept {
                CHECK(settings.graph.TryAssign(asset, StringView()));
                PlantSubgraphPin pin(settings.outputs.GetAllocator());
                pin.id = output;
                pin.type = PlantPinType::Mesh;
                CHECK(pin.name.TryAssign("Tree") && settings.outputs.TryPushBack(Move(pin)));
            });
        const Guid exported = grove.document.Add("Plant.Export");
        plant_graph_tools::SetPlantSettings<PlantExportSettings>(
            grove.document, exported, [&](PlantExportSettings& settings) noexcept {
                if (name != "Grove") {
                    CHECK(settings.assetName.TryAssign(name));
                }
            });
        auto key = PlantSubgraphPinKey(project.env.names, output);
        CHECK(key);
        nodegraph::GraphEdge edge;
        edge.fromNode = node;
        edge.fromPin = key.Value();
        edge.toNode = exported;
        edge.toPin = project.env.Intern("Mesh");
        CHECK(grove.document.Main().edges.TryPushBack(edge));
        return node;
    }

    bool Uses(StringView mesh, AssetId material) noexcept {
        auto entry = project.service->Index().FindById(project.Id(mesh));
        if (!entry) {
            return false;
        }

        for (const PackageDependencyEntry& used : entry.Value()->dependencies) {
            if (used.asset == material) {
                return true;
            }
        }

        return false;
    }

    // path의 그래프나 인스턴스가 만든 머티리얼이다.
    template <class T>
    AssetId MadeMaterial(StringView path) noexcept {
        AssetId made{};
        project.Read<T>(path, [&](const T& value) noexcept {
            REQUIRE(value.barkSheets.Size() == 1);
            made = value.barkSheets[0].material.asset;
        });
        return made;
    }

    PlantBarkProject project;
    PlantTree oak;
    PlantTree grove;
    Guid sheet;
    Guid oakExport;
    Guid output;
    Guid subgraph;
};

} // namespace

// 안쪽 그래프가 구운 시트는 그대로 함께 쓴다.
TEST(PlantSubgraphExport_SharesTheBakedSheet) {
    SubgraphScene scene("plant-subgraph-shared");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    project.Put(GrovePath, scene.grove);
    project.Export(OakPath);
    CHECK(project.Item(1).state == PlantExportState::Written);

    project.Export(GrovePath);
    CHECK(project.items.Size() == 1 && project.Item().state == PlantExportState::Written);
    CHECK(project.Item().attachments > 0);
    CHECK(scene.Uses(GroveMesh, project.Id(SheetMaterialPath)));
    project.Export(GrovePath);
    CHECK(project.Item().state == PlantExportState::Unchanged);

    // 안쪽 그래프를 고치면 바깥 메시도 바뀐다.
    scene.oak.SetLeaf({});
    project.Put(OakPath, scene.oak);
    project.Export(GrovePath);
    CHECK(project.Item().state == PlantExportState::Written && project.Item().attachments == 0);
}

// 안쪽 그래프가 굽지 않았으면 제 폴더에 한 번 굽고, 안쪽 그래프의 머티리얼은 고치지 않는다.
TEST(PlantSubgraphExport_BakesItsOwnCopy) {
    SubgraphScene scene("plant-subgraph-bark");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    (void)scene.AddOak("Second");
    project.Put(GrovePath, scene.grove);

    project.Export(GrovePath, {.isCheck = true});
    CHECK(project.items.Size() == 3 && project.Item(0).IsBarkSheet());
    CHECK(project.Item(0).state == PlantExportState::Planned);
    project.Export(GrovePath);
    REQUIRE(project.items.Size() == 3);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(project.Item(0).subgraph == scene.subgraph &&
          project.Item(0).ShownNode() == scene.subgraph);
    CHECK(project.Item(0).sheetPath.View().StartsWith("/Game/Trees/Oak_Bark_Grove_"));
    CHECK(project.Item(1).state == PlantExportState::Written &&
          project.Item(2).state == PlantExportState::Written);
    const AssetId made = scene.MadeMaterial<PlantGraph>(GrovePath);
    const AssetId inside = project.Id(SheetMaterialPath);
    CHECK(!made.IsNull() && made != inside);
    CHECK(scene.Uses(GroveMesh, made) && !scene.Uses(GroveMesh, inside));
    CHECK(scene.Uses("/Game/Trees/Second", made));
    CHECK(!project.Has(BakedColorPath));
    project.Read<PlantGraph>(
        OakPath, [](const PlantGraph& graph) noexcept { CHECK(graph.barkSheets.IsEmpty()); });

    project.Export(GrovePath);
    for (usize at = 0; at < 3; ++at) {
        CHECK(project.Item(at).state == PlantExportState::Unchanged);
    }
}

// Subgraph를 쓰는 그래프의 인스턴스는 그래프가 만든 머티리얼을 함께 쓴다.
TEST(PlantSubgraphExport_AnInstanceUsesTheCopyOfItsGraph) {
    SubgraphScene scene("plant-subgraph-instance");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    project.Put(GrovePath, scene.grove);
    project.Export(GrovePath);
    const AssetId made = scene.MadeMaterial<PlantGraph>(GrovePath);
    const AssetId grove = project.Id(GrovePath);
    project.Make(TallPath, GeneratedType<PlantGraphInstance>::Id());
    project.Edit<PlantGraphInstance>(TallPath, [&](PlantGraphInstance& instance) noexcept {
        CHECK(instance.graph.TryAssign(grove, StringView()));
    });
    project.Reopen();

    project.Export(TallPath);
    CHECK(project.items.Size() == 1 && project.Item().state == PlantExportState::Written);
    CHECK(project.Item().warnings.IsEmpty());
    CHECK(!made.IsNull() && scene.Uses(TallMesh, made));
    project.Export(TallPath);
    CHECK(project.Item().state == PlantExportState::Unchanged);
}

// 안쪽의 문제는 바깥 노드와 안쪽 그래프를 함께 적는다.
TEST(PlantSubgraphExport_TellsWhereTheProblemIs) {
    SubgraphScene scene("plant-subgraph-problem");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    project.Put(GrovePath, scene.grove);
    scene.oak.SetLeaf(AssetId{Guid{77, 77}});
    project.Put(OakPath, scene.oak);
    project.Export(GrovePath);
    const PlantExportItem& item = project.Item(project.items.Size() - 1);
    CHECK(item.state == PlantExportState::Failed);
    CHECK(item.problem.View().Contains("(in /Game/Trees/Oak, node "));

    // 핀이 바뀌었다.
    scene.oak.RemoveNode(scene.output);
    project.Put(OakPath, scene.oak);
    project.Export(GrovePath);
    CHECK(project.Item().state == PlantExportState::Failed);
    CHECK(project.Item().problem.View().Contains("The pins of the plant graph changed"));
}

// 준 그래프가 바뀌거나 닫히면 한 번 알린다.
TEST(PlantSubgraphExport_PackageGraphsNoticeEdits) {
    SubgraphScene scene("plant-subgraph-source");
    PlantBarkProject& project = scene.project;
    REQUIRE(project.ready);
    EditorPackageSet& packages = project.service->Packages();
    PlantPackageGraphs graphs(project.env.allocator, packages);
    SoftObjectRef<PlantGraph> oak(project.env.allocator);
    REQUIRE(oak.TryAssign(project.Id(OakPath), StringView()));
    usize nodes = 0;
    const auto read = [&]() noexcept {
        return graphs.Read(oak, PlantSubgraphSource::Reader::CreateLambda(
                                    [&nodes](const nodegraph::GraphDocument& document,
                                             Span<const PlantGraphParameter>) noexcept {
                                        nodes = document.graphs[0].nodes.Size();
                                        return Result<void>::Success();
                                    }));
    };
    REQUIRE(read());
    CHECK(nodes == scene.oak.document.Main().nodes.Size() && !graphs.DropChanged());
    REQUIRE(packages.MarkDirty(project.Id(OakPath)));
    CHECK(graphs.DropChanged() && !graphs.DropChanged());

    REQUIRE(oak.TryAssign(project.Id(LeafPath), StringView()));
    auto wrong = read();
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch);
}

} // namespace rocks::test::plant_subgraph_export
