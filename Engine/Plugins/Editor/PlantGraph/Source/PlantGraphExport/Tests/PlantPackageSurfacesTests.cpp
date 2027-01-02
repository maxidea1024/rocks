// 편집 패키지에서 줄기의 단면과 높이 그림을 읽는 시험이다(Docs/Design/Foliage 20.9절).
#include "PlantExportProject.h"

#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>
#include <PlantGraph/Nodes/PlantProfileNodeSettings.generated.h>
#include <PlantGraph/PlantProfile.generated.h>
#include <PlantGraphExport/PlantPackageMeshes.h>
#include <PlantGraphExport/PlantPackageSurfaces.h>
#include <Texture/Texture.generated.h>

namespace rocks::test::plant_package_surfaces_file {

namespace {

using namespace rocks::plant;
using namespace plant_export;

constexpr StringView ProfilePath = "/Game/Trees/Fluted";
constexpr StringView HeightsPath = "/Game/Materials/Bark_Height";

template <class T>
SoftObjectRef<T> RefTo(PlantExportProject& project, AssetId id) noexcept {
    SoftObjectRef<T> reference(project.env.allocator);
    CHECK(reference.TryAssign(id, StringView()));
    return reference;
}

} // namespace

TEST(PlantPackageSurfaces_ReadsAndNoticesEdits) {
    PlantExportProject project("plant-surfaces");
    REQUIRE(project.ready);
    const float radii[] = {1.0f, 2.0f, 3.0f};
    const uint8 heights[] = {0, 51, 255, 102};
    project.AddProfile(ProfilePath, radii);
    project.AddHeights(HeightsPath, heights);
    REQUIRE(project.ready);
    PlantPackageSurfaces surfaces(project.env.allocator, project.service->Packages());
    const auto profile = RefTo<PlantProfile>(project, project.Id(ProfilePath));
    const auto texture = RefTo<Texture2D>(project, project.Id(HeightsPath));
    auto shape = surfaces.FindProfile(profile);
    auto map = surfaces.FindHeights(texture);
    REQUIRE(shape && map);
    CHECK(shape.Value()->At(0.0) == 1.0f && shape.Value()->At(2.0 / 3.0) == 3.0f);
    CHECK(math::IsNearlyEqual(map.Value()->Sample(Vec2(0.375f, 0.5f), 0), 0.2f, 1.0e-5f));
    CHECK(!map.Value()->IsSrgb());
    auto size = surfaces.FindSize(texture);
    CHECK(size && size.Value().width == 4 && size.Value().height == 1);
    // 고치지 않았으면 같은 것을 나눠 쥔다.
    CHECK(surfaces.FindProfile(profile).Value().Get() == shape.Value().Get());
    CHECK(surfaces.FindHeights(texture).Value().Get() == map.Value().Get());

    project.Edit<PlantProfile>(ProfilePath,
                               [](PlantProfile& value) noexcept { value.radii[0] = 5.0f; });
    project.Edit<Texture2D>(HeightsPath, [](Texture2D& value) noexcept { value.srgb = true; });
    auto edited = surfaces.FindProfile(profile);
    auto srgb = surfaces.FindHeights(texture);
    REQUIRE(edited && srgb);
    CHECK(edited.Value()->At(0.0) == 5.0f && shape.Value()->At(0.0) == 1.0f);
    CHECK(srgb.Value()->IsSrgb() && !(srgb.Value()->Hash() == map.Value()->Hash()));
    // 값은 그대로다.
    CHECK(srgb.Value()->Sample(Vec2(0.375f, 0.5f), 0) ==
          map.Value()->Sample(Vec2(0.375f, 0.5f), 0));
}

// 닫았다 열면 편집 세대가 처음부터 다시 센다. 그래도 앞에 읽은 것을 내놓지 않는다.
TEST(PlantPackageSurfaces_NoticesWhatChangedWhileClosed) {
    PlantExportProject project("plant-surfaces-reopen");
    REQUIRE(project.ready);
    const float radii[] = {1.0f, 2.0f, 3.0f};
    project.AddProfile(ProfilePath, radii);
    project.Reopen();
    REQUIRE(project.ready);
    EditorPackageSet& packages = project.service->Packages();
    PlantPackageSurfaces surfaces(project.env.allocator, packages);
    PlantPackageMeshes meshes(project.env.allocator, packages);
    const auto profile = RefTo<PlantProfile>(project, project.Id(ProfilePath));
    const auto leaf = RefTo<StaticMesh>(project, project.Id(LeafPath));
    auto shape = surfaces.FindProfile(profile);
    auto mesh = meshes.Find(leaf);
    REQUIRE(shape && mesh);
    const uint64 generation = packages.Find(profile.asset)->generation;
    project.Edit<PlantProfile>(ProfilePath,
                               [](PlantProfile& value) noexcept { value.radii[0] = 5.0f; });
    REQUIRE(packages.DiscardOpened({}));
    CHECK(packages.Find(profile.asset) == nullptr && packages.Find(leaf.asset) == nullptr);
    auto changed = surfaces.FindProfile(profile);
    REQUIRE(changed);
    CHECK(packages.Find(profile.asset)->generation == generation);
    CHECK(changed.Value()->At(0.0) == 5.0f);
    // 다시 읽은 메시도 같은 내용이다.
    auto again = meshes.Find(leaf);
    REQUIRE(again);
    CHECK(again.Value()->Hash() == mesh.Value()->Hash());
}

// 편집기가 프레임마다 묻는다. 바뀐 것이 없으면 그대로 두고, 바뀌거나 닫힌 것만 버린다.
TEST(PlantPackageSurfaces_DropsOnlyWhatChanged) {
    PlantExportProject project("plant-surfaces-drop");
    REQUIRE(project.ready);
    const float radii[] = {1.0f, 2.0f, 3.0f};
    project.AddProfile(ProfilePath, radii);
    project.Reopen();
    REQUIRE(project.ready);
    EditorPackageSet& packages = project.service->Packages();
    PlantPackageSurfaces surfaces(project.env.allocator, packages);
    PlantPackageMeshes meshes(project.env.allocator, packages);
    const auto profile = RefTo<PlantProfile>(project, project.Id(ProfilePath));
    const auto leaf = RefTo<StaticMesh>(project, project.Id(LeafPath));
    REQUIRE(surfaces.FindProfile(profile) && meshes.Find(leaf));
    CHECK(!surfaces.DropChanged() && !meshes.DropChanged());

    project.Edit<PlantProfile>(ProfilePath,
                               [](PlantProfile& value) noexcept { value.radii[0] = 5.0f; });
    CHECK(surfaces.DropChanged() && !meshes.DropChanged());
    // 이미 버렸다.
    CHECK(!surfaces.DropChanged());

    REQUIRE(surfaces.FindProfile(profile));
    REQUIRE(packages.DiscardOpened({}));
    CHECK(surfaces.DropChanged() && meshes.DropChanged());

    // 모두 버린 뒤에는 처음부터 읽는다.
    auto mesh = meshes.Find(leaf);
    REQUIRE(mesh);
    meshes.Clear();
    CHECK(!meshes.DropChanged());
    auto again = meshes.Find(leaf);
    REQUIRE(again);
    CHECK(again.Value().Get() != mesh.Value().Get());
}

TEST(PlantPackageSurfaces_RefusesOtherAssets) {
    PlantExportProject project("plant-surfaces-bad");
    REQUIRE(project.ready);
    PlantPackageSurfaces surfaces(project.env.allocator, project.service->Packages());
    const AssetId missing{Guid{7, 7}};
    CHECK(!surfaces.FindProfile(RefTo<PlantProfile>(project, missing)));
    CHECK(!surfaces.FindHeights(RefTo<Texture2D>(project, missing)));
    const AssetId bark = project.Id(BarkPath);
    CHECK(surfaces.FindProfile(RefTo<PlantProfile>(project, bark)).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(surfaces.FindHeights(RefTo<Texture2D>(project, bark)).Error() == ErrorCode::TypeMismatch);
}

// 그림을 고치면 내보내기가 메시를 다시 쓴다.
TEST(PlantExporter_ExportsAgainWhenTheSurfaceChanges) {
    PlantExportProject project("plant-export-surface");
    REQUIRE(project.ready);
    const float radii[] = {1.5f, 1.0f, 1.5f, 1.0f};
    const uint8 heights[] = {0, 255, 0, 255};
    project.AddProfile(ProfilePath, radii);
    project.AddHeights(HeightsPath, heights);
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    const Guid node = tree.document.Add("Plant.PlantProfile");
    const AssetId profile = project.Id(ProfilePath);
    const AssetId texture = project.Id(HeightsPath);
    plant_graph_tools::SetPlantSettings<PlantProfileNodeSettings>(
        tree.document, node, [&](PlantProfileNodeSettings& settings) noexcept {
            CHECK(settings.profile.TryAssign(profile, StringView()));
        });
    tree.document.Connect(node, "Out", tree.builder, "Profile");
    plant_graph_tools::SetPlantSettings<PlantMeshBuilderSettings>(
        tree.document, tree.builder, [&](PlantMeshBuilderSettings& settings) noexcept {
            CHECK(settings.displacement.texture.TryAssign(texture, StringView()));
        });
    project.Put(OakPath, tree);
    REQUIRE(project.ready);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Unchanged);
    project.Edit<PlantProfile>(ProfilePath,
                               [](PlantProfile& value) noexcept { value.radii[0] = 2.0f; });
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Written);
    project.Delete(HeightsPath);
    project.Export(OakPath);
    CHECK(project.Item().state == PlantExportState::Failed && !project.Item().problem.IsEmpty());
}

} // namespace rocks::test::plant_package_surfaces_file
