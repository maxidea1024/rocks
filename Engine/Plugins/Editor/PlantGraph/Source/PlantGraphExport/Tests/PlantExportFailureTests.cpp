// 내보내기가 실패할 때 남는 것의 시험이다(Docs/Design/Foliage 19.10절 "실패").
#include "PlantExportProject.h"

#include <Base/InitializerList.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/PlantGraph.generated.h>

namespace rocks::test::plant_export_failure {

using namespace plant;
using namespace plant_export;

namespace {

constexpr StringView MeshPath = "/Game/Trees/Oak_Mesh";

constexpr uint32 StopLimit = 200;

// 실패하고 프로젝트가 그대로인지다.
bool LeavesNothing(PlantExportProject& project) noexcept {
    const usize files = project.AssetCount();
    const uint32 writes = project.files.WriteCalls();
    project.Export(OakPath);
    return project.Item().state == PlantExportState::Failed && !project.Item().problem.IsEmpty() &&
           project.AssetCount() == files && project.files.WriteCalls() == writes;
}

} // namespace

TEST(PlantExportFailure_MissingAssetsChangeNothing) {
    PlantExportProject project("plant-failure-missing");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    tree.SetLeaf(AssetId{Guid{7, 7}});
    project.Put(OakPath, tree);
    CHECK(LeavesNothing(project));

    tree.SetLeaf(project.Id(LeafPath));
    tree.SetBark(AssetId{Guid{7, 8}});
    project.Put(OakPath, tree);
    CHECK(LeavesNothing(project));

    // 메시를 잇지 않은 Export 노드다.
    tree.SetBark(project.Id(BarkPath));
    tree.RemoveNode(tree.distributor);
    project.Put(OakPath, tree);
    CHECK(LeavesNothing(project));
}

// 밖으로 낸 값이 Export 노드에도 들어가고, 넣을 수 없으면 그 까닭을 알린다.
TEST(PlantExport_PutsTheParametersFirst) {
    PlantExportProject project("plant-parameters");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid exported = tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    const auto setTarget = [&](Guid node) noexcept {
        project.Edit<PlantGraph>(OakPath, [&](PlantGraph& graph) noexcept {
            Allocator& allocator = graph.parameters.GetAllocator();
            PlantGraphParameter leaves(allocator);
            leaves.id = Guid{1, 2};
            leaves.type = PlantParameterType::Toggle;
            PlantParameterTarget target(allocator);
            target.node = node;
            PropertyBindingSegment segment;
            for (const FieldSchema& field : GeneratedType<PlantExportSettings>::Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == "exportFoliage") {
                    segment.field = field.id;
                }
            }

            graph.parameters.Clear();
            CHECK(target.path.TryPushBack(segment) && leaves.targets.TryPushBack(Move(target)) &&
                  graph.parameters.TryPushBack(Move(leaves)));
        });
        project.Reopen();
    };

    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written && project.Item().attachments > 0);
    setTarget(exported);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written && project.Item().attachments == 0);

    setTarget(Guid{8, 8});
    CHECK(LeavesNothing(project));
    CHECK(project.Item().problem.View().Contains("A parameter could not be set on the node"));
}

// 저장이 어디서 멈추든 다음에 내보내면 온전해진다.
TEST(PlantExportFailure_RecoversAfterAFailedSave) {
    for (const bool isNew : {true, false}) {
        for (uint32 stop = 1; stop < StopLimit; stop += 3) {
            PlantExportProject project("plant-failure-save");
            REQUIRE(project.ready);
            PlantTree tree = project.Tree();
            (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
                settings.collision = PlantCollisionMode::AllGenerations;
            });
            project.Put(OakPath, tree);
            if (!isNew) {
                project.Export(OakPath);
                REQUIRE(project.Item().state == PlantExportState::Written);
                plant_graph_tools::SetPlantSettings<PlantGrowerNodeSettings>(
                    tree.document, tree.document.Main().nodes[0].id,
                    [](PlantGrowerNodeSettings& settings) noexcept {
                        settings.grower.growthCycles = 4;
                    });
                project.Put(OakPath, tree);
            }

            project.files.faults.failWriteCall = project.files.WriteCalls() + stop;
            project.Export(OakPath);
            const bool isWritten = project.Item().state == PlantExportState::Written;
            project.files.faults.failWriteCall = 0;
            // 기록의 저장만 실패하면 메시는 쓴 것이고 알린다.
            CHECK(isWritten || !project.Item().problem.IsEmpty());
            if (isWritten && project.Item().warnings.IsEmpty()) {
                // 모든 쓰기를 지났다.
                break;
            }

            CHECK(stop + 3 < StopLimit);
            project.Export(OakPath);
            CHECK(project.Item().state == PlantExportState::Written ||
                  project.Item().state == PlantExportState::Unchanged);
            CHECK(project.Item().bodies > 0);
            const ObjectHandle skeleton = project.Open("/Game/Trees/Oak_Mesh_Skeleton");
            const ObjectHandle physics = project.Open("/Game/Trees/Oak_Mesh_Physics");
            project.Read<SkeletalMesh>(MeshPath, [&](const SkeletalMesh& mesh) noexcept {
                CHECK(mesh.skeleton.Handle() == skeleton);
                CHECK(mesh.physicsAsset.Handle() == physics);
            });
            project.Export(OakPath);
            CHECK(project.Item().state == PlantExportState::Unchanged);
        }
    }
}

// 읽기 전용인 그래프에는 기록하지 못한다. 메시는 쓰고 알린다.
TEST(PlantExportFailure_ReadOnlyGraphKeepsNoRecord) {
    PlantExportProject project("plant-failure-read-only");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.files.faults.readOnlyPath = "Content/Trees/Oak.rasset";
    project.Reopen();
    REQUIRE(project.ready);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written && project.Has(MeshPath));
    REQUIRE(project.Item().warnings.Size() == 1);
    CHECK(project.Item().warnings[0].View().Contains("cannot keep a record"));
    project.Read<PlantGraph>(
        OakPath, [](const PlantGraph& graph) noexcept { CHECK(graph.exports.IsEmpty()); });
}

} // namespace rocks::test::plant_export_failure
