// 내보낸 메시를 쿠킹하는 시험이다(Docs/Design/Foliage 19.10절 "쿠킹").
#include "../../../../../../Source/Developer/MeshTools/Tests/SkeletalMeshCookScene.h"
#include "PlantBarkProject.h"
#include "PlantExportProject.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Base/InitializerList.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshCook.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureCook.h>

namespace rocks::test::plant_export_cook {

using namespace plant;
using namespace plant_export;
using skeletal_mesh_cook_test::CookOut;
using skeletal_mesh_cook_test::CookScene;
using skeletal_mesh_cook_test::Loaded;

namespace {

// path의 에셋을 쿠킹해 scene의 쿠킹 Registry에 다시 읽는다.
bool CookFromProject(PlantExportProject& project, StringView path, const CookProcessor& processor,
                     CookScene& scene, CookOut& out, Loaded& loaded) noexcept {
    EditorPackageSet& packages = project.service->Packages();
    (void)project.Open(path);
    const EditorPackageInfo* const opened = packages.Find(project.Id(path));
    auto entry = project.service->Index().FindById(project.Id(path));
    if (opened == nullptr || !entry) {
        return false;
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    CookContext context;
    context.allocator = &project.env.allocator;
    context.registry = &packages.Registry();
    context.access = packages.Access();
    context.package = opened->package;
    context.entry = entry.Value();
    context.index = &project.service->Index();
    context.profile = &scene.profile;
    context.cookerVersion = 1;
    context.bulkSource = opened->store;
    context.sink = &out.sink;
    context.failure = &out.failure;
    context.warnings = &out.warnings;
    context.dependencies = &opener;
    auto cooked = processor.Cook(context);
    return cooked && scene.Load(out.sink.Bytes(), loaded);
}

template <class Lod>
uint32 TrianglesOf(const Lod& lod) noexcept {
    uint32 count = 0;
    for (const auto& section : lod.sections) {
        count += section.triangleCount;
    }

    return count;
}

} // namespace

// 스킨 조립 메시다. 줄기와 잎이 모두 계층과 LOD에 들고, 쿠킹한 패키지는 잎을 가리키지 않는다.
TEST(PlantExportCook_CooksASkeletalAssembly) {
    PlantExportProject project("plant-cook-skeletal");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);
    const PlantExportItem& item = project.Item();
    REQUIRE(item.state == PlantExportState::Written && item.attachments > 0);

    CookScene scene;
    REQUIRE(scene.ready);
    scene.profile.polyte = true;
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(CookFromProject(project, item.meshPath.View(), SkeletalMeshCookProcessor(), scene, out,
                            loaded));
    const SkeletalMesh* const mesh = scene.LoadedMesh(loaded);
    REQUIRE(mesh != nullptr && ValidateSkeletalMesh(*mesh, scene.allocator));
    CHECK(out.warnings.IsEmpty() && mesh->assembly.IsEmpty() && mesh->polyte.IsPresent());
    CHECK(mesh->bones.bones.Size() == item.bones);
    REQUIRE(!mesh->renderData.lods.IsEmpty() && mesh->renderData.lods[0].sections.Size() == 2);
    const auto& sections = mesh->renderData.lods[0].sections;
    CHECK(sections[0].triangleCount == item.triangles && sections[1].triangleCount > 0);
    CHECK(mesh->polyte.triangleCount == TrianglesOf(mesh->renderData.lods[0]));
}

// 잎을 펼친 정적 메시다. 내보낼 때 알린 삼각형이 모두 계층에 든다. LOD 0은 줄인 대체 메시다.
TEST(PlantExportCook_CooksAnExpandedMesh) {
    PlantExportProject project("plant-cook-static");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        settings.meshType = PlantExportMeshType::Static;
        settings.createAssembly = false;
        settings.collision = PlantCollisionMode::TrunkOnly;
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    const PlantExportItem& item = project.Item();
    REQUIRE(item.state == PlantExportState::Written && item.capsules > 0);

    CookScene scene;
    REQUIRE(scene.ready);
    scene.profile.polyte = true;
    CookOut out(scene.allocator);
    Loaded loaded;
    REQUIRE(CookFromProject(project, item.meshPath.View(), StaticMeshCookProcessor(), scene, out,
                            loaded));
    auto borrowed = scene.cooked->Resolve<StaticMesh>(scene.cooked->OwnerAccess(), loaded.mesh);
    REQUIRE(borrowed);
    auto value = borrowed.Value().Get();
    REQUIRE(value);
    const StaticMesh& mesh = *value.Value();
    CHECK(out.warnings.IsEmpty() && mesh.polyte.IsPresent());
    CHECK(mesh.simpleCollision.capsules.Size() == item.capsules);
    REQUIRE(!mesh.renderData.lods.IsEmpty() && mesh.renderData.lods[0].sections.Size() == 2);
    CHECK(mesh.polyte.triangleCount == item.triangles);
}

// 16비트 원본에서 구운 색이다. 선형으로 적히고, 쿠킹하면 sRGB 형식이 된다.
TEST(PlantExportCook_CooksABakedSheet) {
    constexpr StringView DeepPath = "/Game/Materials/Deep";
    PlantBarkProject project("plant-cook-sheet");
    REQUIRE(project.ready);
    project.AddDeepImage(DeepPath, 32768);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    project.EditSheet(tree, sheet, [&](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.strips[0].textures[0].texture.TryAssign(project.Id(DeepPath), StringView()));
    });
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);
    REQUIRE(project.Item(0).state == PlantExportState::Written);

    for (const StringView path : {BakedColorPath, BakedNormalPath}) {
        CookScene scene;
        REQUIRE(scene.ready);
        CookOut out(scene.allocator);
        Loaded loaded;
        REQUIRE(CookFromProject(project, path, TextureCookProcessor(), scene, out, loaded));
        auto borrowed = scene.cooked->Resolve<Texture2D>(scene.cooked->OwnerAccess(), loaded.mesh);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        const Texture2D& texture = *value.Value();
        CHECK(out.warnings.IsEmpty() && texture.platformData.sizeX == 512);
        CHECK(texture.srgb == (path == BakedColorPath ? 1 : 0));
        if (path != BakedColorPath) {
            continue;
        }

        // 마지막 mip은 한 색뿐인 BC1 블록이다. 그 첫 색을 본다. 선형 0.5는 sRGB로 188이다.
        auto package = scene.cooked->Resolve<Package>(scene.cooked->OwnerAccess(), loaded.package);
        REQUIRE(package);
        auto owner = package.Value().Get();
        REQUIRE(owner);
        auto tail = owner.Value()->BulkBytes(texture.platformData.tailBulk);
        REQUIRE(tail && tail.Value().Size() >= 8);
        const uint8* const block = tail.Value().Data() + tail.Value().Size() - 8;
        const uint32 green = ((block[0] | block[1] << 8) >> 5) & 63;
        CHECK(green >= 45 && green <= 48);
    }
}

} // namespace rocks::test::plant_export_cook
