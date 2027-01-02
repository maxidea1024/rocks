// 구운 그림을 머티리얼에 넣는 시험이다(Docs/Design/Foliage 20.9절 "에셋").
#include "../Private/PlantBarkMaterial.h"
#include "PlantBarkProject.h"

#include <Base/InitializerList.h>
#include <Material/MaterialInstance.generated.h>
#include <Texture/Texture.generated.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.generated.h>

namespace rocks::test::plant_bark_material {

using namespace plant;
using namespace plant_export;

namespace {

bool HasWarning(const PlantExportItem& item, StringView text) noexcept {
    for (const String& warning : item.warnings) {
        if (warning.View().Contains(text)) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(PlantBarkMaterial_FindsParametersByName) {
    const auto matches = [](StringView name, PlantBarkChannel channel) noexcept {
        return IsPlantBarkParameter(name, channel, StringView());
    };
    CHECK(matches("Base Color", PlantBarkChannel::BaseColor) &&
          matches("base_color", PlantBarkChannel::BaseColor) &&
          matches("ALBEDO", PlantBarkChannel::BaseColor));
    CHECK(matches("Ambient-Occlusion", PlantBarkChannel::AmbientOcclusion) &&
          matches("Nor", PlantBarkChannel::Normal) &&
          matches("Height", PlantBarkChannel::Displacement) &&
          matches("Bump", PlantBarkChannel::Bump) && matches("Cav", PlantBarkChannel::Cavity) &&
          matches("gls", PlantBarkChannel::Gloss) &&
          matches("Rough", PlantBarkChannel::Roughness) &&
          matches("Spec", PlantBarkChannel::Specular));
    CHECK(!matches("Base Color 2", PlantBarkChannel::BaseColor) &&
          !matches("Normal", PlantBarkChannel::BaseColor) &&
          !matches("", PlantBarkChannel::BaseColor) && !matches("Nor", PlantBarkChannel::Bump));
    CHECK(IsPlantBarkParameter("Moss", PlantBarkChannel::Custom, "Moss"));
    CHECK(!IsPlantBarkParameter("moss", PlantBarkChannel::Custom, "Moss"));
}

// 이름이 맞는 파라미터가 없으면 알리고, 있는 것만 바꾼다.
TEST(PlantBarkMaterial_TellsWhatHasNoParameter) {
    PlantBarkProject project("plant-bark-parameters");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(HasWarning(project.Item(0), "no texture parameter for Normal") &&
          !HasWarning(project.Item(0), "no texture parameter for BaseColor"));
    project.Read<MaterialInstance>(SheetMaterialPath,
                                   [](const MaterialInstance& instance) noexcept {
                                       CHECK(instance.textureOverrides.Size() == 1);
                                   });
}

// 사람이 다른 그림을 넣으면, 바뀐 것이 없을 때는 그대로 두고 다시 구울 때는 알리고 바꾼다.
TEST(PlantBarkMaterial_KeepsAChoiceUntilTheNextBake) {
    PlantBarkProject project("plant-bark-choice");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);

    const ObjectHandle chosen = project.Open(ColorPath);
    const ObjectHandle owner = project.Open(SheetMaterialPath);
    project.Edit<MaterialInstance>(SheetMaterialPath, [&](MaterialInstance& instance) noexcept {
        EditorPackageSet& packages = project.service->Packages();
        REQUIRE(instance.textureOverrides.Size() == 1);
        CHECK(packages.Registry().SetElementReference(packages.Access(), owner,
                                                      instance.textureOverrides, 0,
                                                      instance.textureOverrides[0].value, chosen));
    });
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged &&
          project.Item(0).warnings.IsEmpty());
    CHECK(project.Shows(SheetMaterialPath, ColorPath));

    project.EditSheet(tree, sheet, [](PlantBarkSheetSettings& settings) noexcept {
        settings.strips[0].tilesAlong = 2;
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written &&
          HasWarning(project.Item(0), ColorPath));
    CHECK(project.Shows(SheetMaterialPath, BakedColorPath) &&
          !project.Shows(SheetMaterialPath, ColorPath));
}

// 굽지 않아도 새로 고른 머티리얼에는 넣는다.
TEST(PlantBarkMaterial_FillsANewlyChosenMaterial) {
    PlantBarkProject project("plant-bark-other-material");
    REQUIRE(project.ready);
    constexpr StringView SecondPath = "/Game/Materials/Second";
    constexpr StringView Parameters[] = {"Base Color", "Normal"};
    project.AddMaterial(SecondPath, Parameters);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);

    const uint32 writes = project.files.WriteCalls();
    project.EditSheet(tree, sheet, [&](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.material.TryAssign(project.Id(SecondPath), StringView()));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written &&
          project.Item(0).warnings.IsEmpty() && project.files.WriteCalls() > writes);
    CHECK(project.Shows(SecondPath, BakedColorPath) && project.Shows(SecondPath, BakedNormalPath));
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged);
}

// 머티리얼 하나를 시트 둘이 쓰거나 같은 그림을 만들면 둘 다 굽지 않는다.
TEST(PlantBarkMaterial_RefusesSheetsThatOverwriteEachOther) {
    for (const bool sharesName : {false, true}) {
        PlantBarkProject project("plant-bark-shared");
        REQUIRE(project.ready);
        PlantTree tree = project.Tree();
        (void)project.AddSheet(tree);
        (void)tree.AddExport([](PlantExportSettings&) noexcept {});
        const Guid grower = tree.document.Main().nodes[0].id;
        const Guid builder = tree.document.AddAfter(grower, "Plant.MeshBuilder");
        const Guid sheet = tree.document.Add("Plant.BarkSheet");
        tree.document.Connect(sheet, "Out", builder, "BarkSheet");
        project.EditSheet(tree, sheet, [&](PlantBarkSheetSettings& settings) noexcept {
            if (sharesName) {
                CHECK(settings.material.TryAssign(AssetId{}, StringView()));
            } else {
                CHECK(settings.assetName.TryAssign("Second"));
            }
        });
        plant_graph_tools::SetPlantSettings<PlantMeshBuilderSettings>(
            tree.document, builder, [&](PlantMeshBuilderSettings& settings) noexcept {
                settings.materials.layers[0].usesBarkSheet = true;
                CHECK(settings.materials.layers[0].material.TryAssign(project.Id(BarkPath),
                                                                      StringView()));
            });
        const Guid exported = tree.document.AddAfter(builder, "Plant.Export", "Mesh");
        plant_graph_tools::SetPlantSettings<PlantExportSettings>(
            tree.document, exported, [](PlantExportSettings& settings) noexcept {
                CHECK(settings.assetName.TryAssign("SecondMesh"));
            });
        project.Put(OakPath, tree);
        project.Export(OakPath);
        REQUIRE(project.items.Size() == 4);
        for (usize index = 0; index < 4; ++index) {
            CHECK(project.Item(index).state == PlantExportState::Failed);
        }

        const StringView reason = sharesName ? "makes the same asset" : "the same material";
        CHECK(project.Item(0).problem.View().Contains(reason) &&
              project.Item(1).problem.View().Contains(reason));
        CHECK(project.Item(2).problem.View().Contains("bark sheet"));
        CHECK(!project.Has(BakedColorPath));
    }
}

} // namespace rocks::test::plant_bark_material
