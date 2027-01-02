// 식물을 에셋으로 내보내는 시험이다(Docs/Design/Foliage 19.10절 "새로 쓰기").
#include "PlantExportProject.h"

#include <Animation/Skeleton.generated.h>
#include <Material/Material.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PlantGraph/PlantGraph.generated.h>

namespace rocks::test::plant_export {

using namespace plant;

// 기본 설정은 스킨 조립 메시와 스켈레톤을 만든다. 바뀌지 않으면 어떤 파일도 쓰지 않는다.
TEST(PlantExporter_WritesASkeletalAssembly) {
    PlantExportProject project("plant-export-skeletal");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid node = tree.AddExport([](PlantExportSettings& settings) noexcept {
        settings.collision = PlantCollisionMode::AllGenerations;
    });
    project.Put(OakPath, tree);
    REQUIRE(project.ready);
    const usize before = project.AssetCount();
    project.Export(OakPath);
    const PlantExportItem& item = project.Item();
    REQUIRE(item.state == PlantExportState::Written);
    CHECK(item.node == node && item.meshPath.View() == "/Game/Trees/Oak_Mesh");
    CHECK(item.mesh == project.Id("/Game/Trees/Oak_Mesh") && item.warnings.IsEmpty());
    CHECK(item.bones > 1 && item.attachments > 0 && item.bodies > 0);
    CHECK(project.AssetCount() == before + 3);
    const ObjectHandle skeleton = project.Open("/Game/Trees/Oak_Mesh_Skeleton");
    const ObjectHandle physics = project.Open("/Game/Trees/Oak_Mesh_Physics");
    project.Read<SkeletalMesh>("/Game/Trees/Oak_Mesh", [&](const SkeletalMesh& mesh) noexcept {
        CHECK(mesh.skeleton.Handle() == skeleton && mesh.physicsAsset.Handle() == physics);
        CHECK(mesh.assembly.parts.Size() == 1);
        CHECK(mesh.assembly.attachments.Size() == item.attachments);
        CHECK(mesh.materialSlots.Size() == 2 && mesh.virtualGeometry.enabled);
    });
    project.Read<PhysicsAsset>(
        "/Game/Trees/Oak_Mesh_Physics",
        [&](const PhysicsAsset& asset) noexcept { CHECK(asset.bodies.Size() == item.bodies); });
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.exports.Size() == 1);
        CHECK(graph.exports[0].node == node && graph.exports[0].mesh.asset == item.mesh);
        CHECK(graph.exports[0].fingerprint != ContentHash{});
    });

    Array<uint8> mesh(project.env.allocator);
    REQUIRE(mesh.TryAppend(project.Bytes("/Game/Trees/Oak_Mesh")));
    const uint32 writes = project.files.WriteCalls();
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Unchanged);
    CHECK(project.files.WriteCalls() == writes);

    PlantExportOptions forced;
    forced.isForced = true;
    project.Export(OakPath, forced);
    CHECK(project.Item().state == PlantExportState::Written);
    CHECK(project.files.WriteCalls() > writes);
    CHECK(project.Id("/Game/Trees/Oak_Mesh") == project.Item().mesh);
}

// 정적 메시로 펼치면 잎의 삼각형이 메시에 들고 본과 스켈레톤은 없다. 충돌은 메시에 든다.
TEST(PlantExporter_ExpandsLeavesIntoAStaticMesh) {
    PlantExportProject project("plant-export-static");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.folder.TryAssign("/Game/Out") && settings.assetName.TryAssign("Flat"));
        settings.meshType = PlantExportMeshType::Static;
        settings.createAssembly = false;
        settings.collision = PlantCollisionMode::TrunkOnly;
    });
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Bare"));
        settings.meshType = PlantExportMeshType::Static;
        settings.exportFoliage = false;
    });
    project.Put(OakPath, tree);
    const usize before = project.AssetCount();
    project.Export(OakPath);
    REQUIRE(project.items.Size() == 2);
    REQUIRE(project.Item(0).state == PlantExportState::Written);
    REQUIRE(project.Item(1).state == PlantExportState::Written);
    CHECK(project.Item(0).meshPath.View() == "/Game/Out/Flat");
    CHECK(project.Item(1).meshPath.View() == "/Game/Trees/Bare");
    CHECK(project.AssetCount() == before + 2);
    CHECK(project.Item(0).bones == 0 && project.Item(0).attachments == 0);
    CHECK(project.Item(0).triangles > project.Item(1).triangles);
    project.Read<StaticMesh>("/Game/Out/Flat", [&](const StaticMesh& mesh) noexcept {
        CHECK(mesh.assembly.IsEmpty() && mesh.materialSlots.Size() == 2);
        CHECK(mesh.simpleCollision.capsules.Size() == project.Item(0).capsules);
        CHECK(mesh.simpleCollision.capsules.Size() > 0);
    });
    project.Read<StaticMesh>("/Game/Trees/Bare", [](const StaticMesh& mesh) noexcept {
        CHECK(mesh.materialSlots.Size() == 1 && mesh.simpleCollision.capsules.IsEmpty());
    });
}

// 보기만 하면 쓸 내용을 알려 주고 파일은 그대로다. 잠금 없이도 된다.
TEST(PlantExporter_CheckWritesNothing) {
    PlantExportProject project("plant-export-check");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    const uint32 writes = project.files.WriteCalls();
    PlantExportOptions options;
    options.isCheck = true;
    const AssetId id = project.Id(OakPath);
    REQUIRE(ExportPlantGraphs(*project.service, nullptr, {&id, 1}, options, project.items));
    CHECK(project.Item().state == PlantExportState::Planned);
    CHECK(project.Item().triangles > 0 && project.Item().mesh.IsNull());
    CHECK(project.files.WriteCalls() == writes && !project.Has("/Game/Trees/Oak_Mesh"));

    options.isCheck = false;
    auto refused = ExportPlantGraphs(*project.service, nullptr, {&id, 1}, options, project.items);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
}

// 같은 에셋을 만드는 두 노드는 모두 실패하고, 나머지 노드는 내보낸다.
TEST(PlantExporter_RefusesTwoNodesOfOneAsset) {
    PlantExportProject project("plant-export-conflict");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("oak_mesh"));
        settings.meshType = PlantExportMeshType::Static;
    });
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Alone"));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    REQUIRE(project.items.Size() == 3);
    for (usize index = 0; index < 2; ++index) {
        CHECK(project.Item(index).state == PlantExportState::Failed);
        CHECK(project.Item(index).problem.View().Contains("another Export node"));
    }

    CHECK(project.Item(2).state == PlantExportState::Written);
    CHECK(!project.Has("/Game/Trees/Oak_Mesh") && project.Has("/Game/Trees/Alone"));
}

// Export 노드가 없는 그래프와 그래프가 아닌 것도 결과를 하나씩 남기고, 나머지를 계속한다.
TEST(PlantExporter_GoesOnAfterAGraphItCannotExport) {
    PlantExportProject project("plant-export-several");
    REQUIRE(project.ready);
    PlantTree bare = project.Tree();
    project.Put("/Game/Trees/Bare", bare);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    REQUIRE(project.ready);
    const AssetId graphs[] = {project.Id("/Game/Trees/Bare"), project.Id(BarkPath),
                              AssetId{Guid{1, 1}}, project.Id(OakPath), project.Id(OakPath)};
    REQUIRE(ExportPlantGraphs(*project.service, &project.lock, graphs, {}, project.items));
    REQUIRE(project.items.Size() == 4);
    CHECK(project.Item(0).state == PlantExportState::NoExportNode);
    CHECK(project.Item(1).state == PlantExportState::Failed && !project.Item(1).problem.IsEmpty());
    CHECK(project.Item(2).state == PlantExportState::Failed && !project.Item(2).problem.IsEmpty());
    CHECK(project.Item(3).state == PlantExportState::Written);
    CHECK(project.Item(3).graphPath.View() == OakPath);
    // 내보내면서 연 것은 모두 닫는다.
    Array<AssetId> open(project.env.allocator);
    CHECK(project.service->Packages().CollectOpen(open) && open.IsEmpty());
}

// 계산을 취소하면 호출이 실패하고 아무것도 남지 않는다.
TEST(PlantExporter_CanBeCancelled) {
    PlantExportProject project("plant-export-cancel");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    const usize before = project.AssetCount();
    auto source = CancelSource::Create(project.env.allocator);
    REQUIRE(source);
    source.Value().Cancel();
    PlantExportOptions options;
    options.cancel = source.Value().Token();
    const AssetId id = project.Id(OakPath);
    auto cancelled =
        ExportPlantGraphs(*project.service, &project.lock, {&id, 1}, options, project.items);
    CHECK(!cancelled && cancelled.Error() == ErrorCode::Cancelled);
    CHECK(project.AssetCount() == before);
}

// 먼 거리의 복셀은 잎의 구멍을 모르므로 Masked 머티리얼을 알린다.
TEST(PlantExporter_WarnsAboutMaskedLeaves) {
    PlantExportProject project("plant-export-masked");
    REQUIRE(project.ready);
    project.Edit<Material>(OtherPath, [](Material& material) noexcept {
        material.traits.blendMode = BlendMode::Masked;
    });
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Area"));
        settings.shapePreservation = VirtualGeometryShapePreservation::PreserveArea;
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    REQUIRE(project.items.Size() == 2);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(project.Item(0).warnings.Size() == 1 && project.Item(1).warnings.IsEmpty());
}

} // namespace rocks::test::plant_export
