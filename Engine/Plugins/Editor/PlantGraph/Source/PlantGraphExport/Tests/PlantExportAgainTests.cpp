// 이미 있는 에셋에 다시 내보내는 시험이다(Docs/Design/Foliage 19.10절 "다시 쓰기"와 "기록").
#include "PlantExportProject.h"

#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <Platform/Memory.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraphExport/PlantExportJob.h>

namespace rocks::test::plant_export_again {

using namespace plant;
using namespace plant_export;
using plant_graph_tools::PlantToolsEnv;

namespace {

constexpr StringView MeshPath = "/Game/Trees/Oak_Mesh";
constexpr StringView SkeletonPath = "/Game/Trees/Oak_Mesh_Skeleton";
constexpr StringView PhysicsPath = "/Game/Trees/Oak_Mesh_Physics";

// 나무 하나를 내보낸 프로젝트다.
struct Exported {
    template <class Fill>
    Exported(const char* tag, Fill&& fill) noexcept : project(tag), tree(project.Tree()) {
        node = tree.AddExport(fill);
        project.Put(OakPath, tree);
        project.Export(OakPath);
        isReady = project.ready && project.Item().state == PlantExportState::Written;
    }

    explicit Exported(const char* tag) noexcept
        : Exported(tag, [](PlantExportSettings&) noexcept {}) {
    }

    // 노드의 설정을 바꾸고 다시 내보낸다.
    template <class Fill>
    PlantExportState Again(Fill&& fill) noexcept {
        plant_graph_tools::SetPlantSettings<PlantExportSettings>(tree.document, node, fill);
        return Again();
    }

    PlantExportState Again() noexcept {
        project.Put(OakPath, tree);
        project.Export(OakPath);
        return project.Item().state;
    }

    AssetId BarkOfMesh() noexcept {
        AssetId material{};
        EditorPackageSet& packages = project.service->Packages();
        ObjectHandle handle{};
        project.Read<SkeletalMesh>(MeshPath, [&](const SkeletalMesh& mesh) noexcept {
            handle = mesh.materialSlots[0].material.Handle();
        });
        if (!handle.IsNull()) {
            auto package = packages.Registry().GetOutermost(packages.Access(), handle);
            material = package ? packages.FindByPackage(package.Value())->id : AssetId{};
        }

        return material;
    }

    void SetBarkOfMesh(AssetId material) noexcept {
        EditorPackageSet& packages = project.service->Packages();
        auto package = packages.Open(material);
        REQUIRE(package);
        auto asset = packages.Registry().FindChild(packages.Access(), package.Value(), "");
        const ObjectHandle owner = project.Open(MeshPath);
        project.Edit<SkeletalMesh>(MeshPath, [&](SkeletalMesh& mesh) noexcept {
            CHECK(packages.Registry().SetElementReference(
                packages.Access(), owner, mesh.materialSlots, 0, mesh.materialSlots[0].material,
                asset.Value()));
        });
    }

    PlantExportProject project;
    PlantTree tree;
    Guid node;
    bool isReady = false;
};

void WithCollision(PlantExportSettings& settings) noexcept {
    settings.collision = PlantCollisionMode::AllGenerations;
}

void Smaller(PlantTree& tree) noexcept {
    const Guid grower = tree.document.Main().nodes[0].id;
    plant_graph_tools::SetPlantSettings<PlantGrowerNodeSettings>(
        tree.document, grower,
        [](PlantGrowerNodeSettings& settings) noexcept { settings.grower.growthCycles = 4; });
}

} // namespace

// 같은 에셋을 고친다. 본이 줄면 스켈레톤에서도 없어지고, 그래도 메시와 맞는다.
TEST(PlantExportAgain_ChangesTheSameAssets) {
    Exported exported("plant-again-same", &WithCollision);
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    const AssetId ids[] = {project.Id(MeshPath), project.Id(SkeletonPath), project.Id(PhysicsPath)};
    const usize bones = project.Item().bones;
    const usize files = project.AssetCount();
    Smaller(exported.tree);
    REQUIRE(exported.Again() == PlantExportState::Written);
    CHECK(project.Id(MeshPath) == ids[0] && project.Id(SkeletonPath) == ids[1] &&
          project.Id(PhysicsPath) == ids[2] && project.AssetCount() == files);
    CHECK(project.Item().bones < bones && project.Item().warnings.IsEmpty());
    project.Read<Skeleton>(SkeletonPath, [&](const Skeleton& skeleton) noexcept {
        CHECK(skeleton.bones.bones.Size() == project.Item().bones);
    });
    CHECK(exported.Again() == PlantExportState::Unchanged);
}

// 그래프의 머티리얼을 바꾸면 메시도 바뀌고, 사람이 메시에서 바꾼 것은 그 뒤로 남는다.
TEST(PlantExportAgain_KeepsMaterialsAPersonChanged) {
    Exported exported("plant-again-materials");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    CHECK(exported.BarkOfMesh() == project.Id(BarkPath));
    exported.tree.SetBark(AssetId{});
    REQUIRE(exported.Again() == PlantExportState::Written);
    CHECK(exported.BarkOfMesh().IsNull());
    exported.tree.SetBark(project.Id(BarkPath));
    REQUIRE(exported.Again() == PlantExportState::Written);
    CHECK(exported.BarkOfMesh() == project.Id(BarkPath));

    exported.SetBarkOfMesh(project.Id(OtherPath));
    Smaller(exported.tree);
    REQUIRE(exported.Again() == PlantExportState::Written);
    CHECK(exported.BarkOfMesh() == project.Id(OtherPath));
}

// Append는 늘 새 메시를 만들고 셋의 번호가 같다. Skip은 있는 메시를 두고 계산하지 않는다.
TEST(PlantExportAgain_FollowsThePolicy) {
    Exported exported("plant-again-policy", &WithCollision);
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    const AssetId first = project.Item().mesh;
    REQUIRE(exported.Again([](PlantExportSettings& settings) noexcept {
        WithCollision(settings);
        settings.existingAsset = PlantExportPolicy::Append;
    }) == PlantExportState::Written);
    CHECK(project.Item().meshPath.View() == "/Game/Trees/Oak_Mesh_2");
    CHECK(project.Has("/Game/Trees/Oak_Mesh_2_Skeleton") &&
          project.Has("/Game/Trees/Oak_Mesh_2_Physics") && project.Id(MeshPath) == first);
    REQUIRE(exported.Again() == PlantExportState::Written);
    CHECK(project.Item().meshPath.View() == "/Game/Trees/Oak_Mesh_3");

    const uint32 writes = project.files.WriteCalls();
    exported.project.Put(OakPath, exported.tree);
    CHECK(exported.Again([](PlantExportSettings& settings) noexcept {
        settings.existingAsset = PlantExportPolicy::Skip;
    }) == PlantExportState::Skipped);
    CHECK(project.Item().mesh == first && project.Item().triangles == 0);
    CHECK(project.files.WriteCalls() > writes);
}

// 충돌을 끄면 물리 에셋을 떼어 내고 알린다. 다시 켜면 같은 것을 이어서 쓴다.
TEST(PlantExportAgain_TurnsCollisionOffAndOn) {
    Exported exported("plant-again-collision", &WithCollision);
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    const AssetId physics = project.Id(PhysicsPath);
    REQUIRE(exported.Again([](PlantExportSettings&) noexcept {}) == PlantExportState::Written);
    CHECK(project.Item().bodies == 0 && project.Item().warnings.Size() == 1);
    CHECK(project.Id(PhysicsPath) == physics);
    project.Read<SkeletalMesh>(MeshPath, [](const SkeletalMesh& mesh) noexcept {
        CHECK(mesh.physicsAsset.Handle().IsNull());
    });
    CHECK(exported.Again() == PlantExportState::Unchanged);

    REQUIRE(exported.Again(&WithCollision) == PlantExportState::Written);
    CHECK(project.Id(PhysicsPath) == physics && project.Item().bodies > 0);
    const ObjectHandle asset = project.Open(PhysicsPath);
    project.Read<SkeletalMesh>(MeshPath, [&](const SkeletalMesh& mesh) noexcept {
        CHECK(mesh.physicsAsset.Handle() == asset);
    });
}

// 사람이 고친 충돌은 몇 번을 다시 내보내도 남는다.
TEST(PlantExportAgain_KeepsEditedCollision) {
    const auto flat = [](PlantExportSettings& settings) noexcept {
        WithCollision(settings);
        settings.meshType = PlantExportMeshType::Static;
    };
    Exported exported("plant-again-edited-static", flat);
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    project.Edit<StaticMesh>(MeshPath, [](StaticMesh& mesh) noexcept {
        REQUIRE(!mesh.simpleCollision.capsules.IsEmpty());
        mesh.simpleCollision.capsules[0].radius = 77.0;
    });
    PlantExportOptions forced;
    forced.isForced = true;
    for (uint32 round = 0; round < 2; ++round) {
        project.Export(OakPath, forced);
        REQUIRE(project.Item().state == PlantExportState::Written);
        CHECK(project.Item().warnings.Size() == 1);
        project.Read<StaticMesh>(MeshPath, [](const StaticMesh& mesh) noexcept {
            CHECK(mesh.simpleCollision.capsules[0].radius == 77.0);
        });
    }
}

TEST(PlantExportAgain_KeepsAnEditedPhysicsAsset) {
    Exported exported("plant-again-edited-physics", &WithCollision);
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    project.Edit<PhysicsAsset>(PhysicsPath, [](PhysicsAsset& asset) noexcept {
        REQUIRE(!asset.bodies.IsEmpty() && !asset.bodies[0].geometry.capsules.IsEmpty());
        asset.bodies[0].geometry.capsules[0].radius = 77.0;
    });
    PlantExportOptions forced;
    forced.isForced = true;
    project.Export(OakPath, forced);
    REQUIRE(project.Item().state == PlantExportState::Written);
    CHECK(project.Item().warnings.Size() == 1);
    const ObjectHandle kept = project.Open(PhysicsPath);
    project.Read<PhysicsAsset>(PhysicsPath, [](const PhysicsAsset& asset) noexcept {
        CHECK(asset.bodies[0].geometry.capsules[0].radius == 77.0);
    });
    project.Read<SkeletalMesh>(MeshPath, [&](const SkeletalMesh& mesh) noexcept {
        CHECK(mesh.physicsAsset.Handle() == kept);
    });
}

// 쓸 수 없는 자리는 까닭을 알리고 그대로 둔다.
TEST(PlantExportAgain_RefusesAssetsItDidNotMake) {
    Exported exported("plant-again-refuse");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    const uint32 writes = project.files.WriteCalls();
    // 스킨 메시의 자리에 정적 메시를 쓰지 않는다.
    CHECK(exported.Again([](PlantExportSettings& settings) noexcept {
        settings.meshType = PlantExportMeshType::Static;
    }) == PlantExportState::Failed);
    CHECK(project.Item().issue == PlantExportIssue::WrongType);

    // 메시가 없으면 거기 있는 스켈레톤은 남의 것이다.
    project.Delete(MeshPath);
    PlantTree other = project.Tree();
    (void)other.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Oak_Mesh"));
    });
    project.Put("/Game/Trees/Other", other);
    project.Export("/Game/Trees/Other");
    CHECK(project.Item().state == PlantExportState::Failed);
    CHECK(project.Item().issue == PlantExportIssue::NotOurs);

    CHECK(exported.Again([](PlantExportSettings& settings) noexcept {
        CHECK(settings.folder.TryAssign("Trees"));
    }) == PlantExportState::Failed);
    CHECK(project.Item().issue == PlantExportIssue::InvalidPath);
    CHECK(project.files.WriteCalls() > writes);
}

// 이름을 바꾸면 새 메시를 만들고 앞의 것이 어디 있는지 알린다.
TEST(PlantExportAgain_TellsWhereTheEarlierMeshIs) {
    Exported exported("plant-again-rename");
    REQUIRE(exported.isReady);
    REQUIRE(exported.Again([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Elm"));
    }) == PlantExportState::Written);
    PlantExportProject& project = exported.project;
    CHECK(project.Has(MeshPath) && project.Has("/Game/Trees/Elm"));
    REQUIRE(project.Item().warnings.Size() == 1);
    CHECK(project.Item().warnings[0].View().Contains(MeshPath));
}

// 메시가 가리키는 스켈레톤을 지우면 메시를 열 수 없어 알린다. 떼어 내고 지웠으면 다시 만든다.
TEST(PlantExportAgain_RestoresADeletedSkeleton) {
    Exported exported("plant-again-deleted");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    project.Delete(SkeletonPath);
    REQUIRE(!project.Has(SkeletonPath));
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Failed);
    CHECK(project.Item().problem.View().Contains("MissingDependency"));

    Exported detached("plant-again-detached");
    REQUIRE(detached.isReady);
    EditorPackageSet& packages = detached.project.service->Packages();
    const ObjectHandle mesh = detached.project.Open(MeshPath);
    detached.project.Edit<SkeletalMesh>(MeshPath, [&](SkeletalMesh& value) noexcept {
        CHECK(packages.Registry().SetReference(packages.Access(), mesh, value.skeleton,
                                               ObjectHandle{}));
    });
    detached.project.Delete(SkeletonPath);
    detached.project.Export(OakPath);
    CHECK(detached.project.Item().state == PlantExportState::Written);
    CHECK(detached.project.Has(SkeletonPath));
}

TEST(PlantExportAgain_DropsTheRecordOfADeletedNode) {
    Exported exported("plant-again-node");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    exported.tree.RemoveNode(exported.node);
    (void)exported.tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Second"));
    });
    REQUIRE(exported.Again() == PlantExportState::Written);
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.exports.Size() == 1);
        CHECK(graph.exports[0].node != exported.node);
    });
}

// 저장하지 않은 편집이 있는 그래프는 기록만 하고 저장은 맡긴다.
TEST(PlantExportAgain_LeavesAnEditedGraphUnsaved) {
    PlantExportProject project("plant-again-dirty");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid node = tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    EditorPackageSet& packages = project.service->Packages();
    const AssetId id = project.Id(OakPath);
    (void)project.Open(OakPath);
    REQUIRE(packages.MarkDirty(id));
    Array<uint8> before(project.env.allocator);
    REQUIRE(before.TryAppend(project.Bytes(OakPath)));
    REQUIRE(ExportPlantGraphs(*project.service, &project.lock, {&id, 1}, {}, project.items));
    CHECK(project.Item().state == PlantExportState::Written);
    REQUIRE(packages.Find(id) != nullptr);
    CHECK(packages.Find(id)->HasUnsavedContent());
    const Span<const uint8> after = project.Bytes(OakPath);
    CHECK(after.Size() == before.Size() &&
          platform::MemoryCompare(after.Data(), before.Data(), after.Size()) == 0);
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        CHECK(graph.exports.Size() == 1 && graph.exports[0].node == node);
    });
}

// 내보낸 뒤에 누가 메시를 저장했으면 알린다. 다시 쓰면 지워진다.
TEST(PlantExportAgain_TellsThatTheMeshWasEdited) {
    Exported exported("plant-again-touched");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    PlantExportOptions check;
    check.isCheck = true;
    project.Export(OakPath, check);
    CHECK(project.Item().state == PlantExportState::Unchanged && !project.Item().isMeshEdited);
    project.Edit<SkeletalMesh>(
        MeshPath, [](SkeletalMesh& mesh) noexcept { mesh.virtualGeometry.enabled = false; });
    project.Export(OakPath, check);
    CHECK(project.Item().state == PlantExportState::Unchanged && project.Item().isMeshEdited);
    PlantExportOptions forced;
    forced.isForced = true;
    project.Export(OakPath, forced);
    REQUIRE(project.Item().state == PlantExportState::Written);
    project.Export(OakPath, check);
    CHECK(project.Item().state == PlantExportState::Unchanged && !project.Item().isMeshEdited);
}

// 편집기의 다른 부분이 연 메시를 덮어쓰면 그것을 보이는 창이 알아야 한다.
TEST(PlantExportAgain_TellsThatAnOpenMeshWasReplaced) {
    struct Guard final : EditorPackageCloseGuard {
        Result<void> CheckClose(Span<const AssetId>) noexcept override {
            return Result<void>::Success();
        }
        void OnClosed(Span<const AssetId>) noexcept override {
        }
        void OnContentReplaced(AssetId id) noexcept override {
            meshes += id == mesh ? 1 : 0;
            ++count;
        }

        AssetId mesh{};
        uint32 meshes = 0;
        uint32 count = 0;
    };

    Exported exported("plant-again-open");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    EditorPackageSet& packages = project.service->Packages();
    Guard guard;
    guard.mesh = project.Id(MeshPath);
    packages.SetCloseGuard(&guard);
    const auto write = [&project]() noexcept {
        PlantExportOptions forced;
        forced.isForced = true;
        const AssetId graph = project.Id(OakPath);
        Array<PlantExportItem> items(project.env.allocator);
        PlantExportJob job(*project.service, &project.lock, forced, items);
        bool isGood = job.Start({&graph, 1}, {}).IsOk();
        while (isGood && !job.IsDone()) {
            if (job.NeedsWork()) {
                job.Work();
            } else {
                isGood = job.Advance().IsOk();
            }
        }

        return isGood && items.Size() == 1 && items[0].state == PlantExportState::Written;
    };
    CHECK(write());
    CHECK(guard.count == 0);
    (void)project.Open(MeshPath);
    CHECK(write());
    // 메시가 가리키는 뼈대도 함께 열려 있다.
    CHECK(guard.meshes == 1 && guard.count == 2);
    packages.SetCloseGuard(nullptr);
}

// 그래프를 복사할 때 따라온 기록은 쓰지 않는다.
TEST(PlantExportAgain_IgnoresTheRecordOfAnotherGraph) {
    Exported exported("plant-again-owner");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.exports.Size() == 1);
        CHECK(graph.exports[0].graph == project.Id(OakPath).value);
    });
    project.Edit<PlantGraph>(
        OakPath, [](PlantGraph& graph) noexcept { graph.exports[0].graph = Guid{1, 2}; });
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written);
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.exports.Size() == 1);
        CHECK(graph.exports[0].graph == project.Id(OakPath).value);
    });
}

// 조립을 끄면 목록이 비고 잎이 줄기와 한 메시가 된다. 다시 켜면 목록이 돌아온다.
TEST(PlantExportAgain_TurnsTheAssemblyOffAndOn) {
    Exported exported("plant-again-assembly");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    const usize triangles = project.Item().triangles;
    const usize leaves = project.Item().attachments;
    REQUIRE(exported.Again([](PlantExportSettings& settings) noexcept {
        settings.createAssembly = false;
    }) == PlantExportState::Written);
    // 잎은 네모 한 장이다.
    CHECK(project.Item().triangles == triangles + leaves * 2);
    project.Read<SkeletalMesh>(MeshPath, [](const SkeletalMesh& mesh) noexcept {
        CHECK(mesh.assembly.IsEmpty() && mesh.materialSlots.Size() == 2);
    });
    REQUIRE(exported.Again([](PlantExportSettings&) noexcept {}) == PlantExportState::Written);
    project.Read<SkeletalMesh>(MeshPath, [&](const SkeletalMesh& mesh) noexcept {
        CHECK(mesh.assembly.parts.Size() == 1 && mesh.assembly.attachments.Size() == leaves);
    });
}

// 잎 메시의 슬롯이 바뀌면 그래프가 그대로여도 다시 쓴다.
TEST(PlantExportAgain_SeesAChangedLeaf) {
    Exported exported("plant-again-leaf");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    EditorPackageSet& packages = project.service->Packages();
    const ObjectHandle bark = project.Open(BarkPath);
    const ObjectHandle leaf = project.Open(LeafPath);
    project.Edit<StaticMesh>(LeafPath, [&](StaticMesh& mesh) noexcept {
        CHECK(packages.Registry().SetElementReference(packages.Access(), leaf, mesh.materialSlots,
                                                      0, mesh.materialSlots[0].material, bark));
    });
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written);
    // 잎과 나무껍질이 한 머티리얼을 쓴다.
    project.Read<SkeletalMesh>(
        MeshPath, [](const SkeletalMesh& mesh) noexcept { CHECK(mesh.materialSlots.Size() == 1); });
}

// 사람이 단 소켓과 섹션의 설정은 그 본과 섹션이 남아 있으면 남는다.
TEST(PlantExportAgain_KeepsSocketsAndSectionSettings) {
    Exported exported("plant-again-sockets");
    REQUIRE(exported.isReady);
    PlantExportProject& project = exported.project;
    PlantToolsEnv& env = project.env;
    project.Edit<Skeleton>(SkeletonPath, [&](Skeleton& skeleton) noexcept {
        const usize last = skeleton.bones.bones.Size() - 1;
        for (const usize bone : {usize{0}, last}) {
            BoneSocket socket;
            socket.name = env.Intern(bone == 0 ? "Nest" : "Tip");
            socket.boneName = skeleton.bones.bones[bone].name;
            CHECK(skeleton.sockets.TryPushBack(socket));
        }
    });
    project.Edit<SkeletalMesh>(MeshPath, [](SkeletalMesh& mesh) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.castShadow = false;
        CHECK(mesh.sectionInfo.TryPushBack(entry));
    });
    Smaller(exported.tree);
    REQUIRE(exported.Again() == PlantExportState::Written);
    project.Read<Skeleton>(SkeletonPath, [&](const Skeleton& skeleton) noexcept {
        REQUIRE(skeleton.sockets.Size() == 1);
        CHECK(skeleton.sockets[0].name == env.Intern("Nest"));
    });
    project.Read<SkeletalMesh>(MeshPath, [](const SkeletalMesh& mesh) noexcept {
        REQUIRE(mesh.sectionInfo.Size() == 1);
        CHECK(!mesh.sectionInfo[0].info.castShadow);
    });

    // 잎을 펼치면 섹션이 달라져 앞의 설정이 엉뚱한 곳에 남지 않는다.
    REQUIRE(exported.Again([](PlantExportSettings& settings) noexcept {
        settings.createAssembly = false;
    }) == PlantExportState::Written);
    project.Read<SkeletalMesh>(
        MeshPath, [](const SkeletalMesh& mesh) noexcept { CHECK(mesh.sectionInfo.IsEmpty()); });
}

} // namespace rocks::test::plant_export_again
