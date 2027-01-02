// 나무껍질 시트를 에셋으로 굽는 시험이다(Docs/Design/Foliage 20.9절 "에셋").
#include "PlantBarkProject.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <Texture/Texture.generated.h>

namespace rocks::test::plant_bark_export {

using namespace plant;
using namespace plant_export;

namespace {

constexpr StringView MeshPath = "/Game/Trees/Oak_Mesh";

bool IsNear(Color left, Color right) noexcept {
    const auto isNear = [](uint8 a, uint8 b) noexcept { return a > b ? a - b <= 1 : b - a <= 1; };
    return isNear(left.r, right.r) && isNear(left.g, right.g) && isNear(left.b, right.b);
}

// 시트 하나와 Export 노드 하나가 있는 나무를 Oak에 둔다.
Guid PutTree(PlantBarkProject& project) noexcept {
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    return sheet;
}

} // namespace

TEST(PlantBarkExport_BakesTheSheetAndThenNothing) {
    PlantBarkProject project("plant-bark-first");
    REQUIRE(project.ready);
    const Guid sheet = PutTree(project);
    project.Export(OakPath);
    REQUIRE(project.items.Size() == 2);
    const PlantExportItem& baked = project.Item(0);
    CHECK(baked.IsBarkSheet() && baked.node == sheet && baked.textures == 2);
    CHECK(baked.state == PlantExportState::Written &&
          baked.sheetPath.View() == "/Game/Trees/Oak_Bark");
    CHECK(!project.Item(1).IsBarkSheet() && project.Item(1).state == PlantExportState::Written);

    project.Read<Texture2D>(BakedColorPath, [](const Texture2D& texture) noexcept {
        CHECK(texture.srgb == 1 && texture.source.sizeX == 512 && texture.source.sizeY == 512);
        CHECK(texture.compressionSettings == TextureCompressionSettings::Default);
    });
    project.Read<Texture2D>(BakedNormalPath, [](const Texture2D& texture) noexcept {
        CHECK(texture.srgb == 0);
        CHECK(texture.compressionSettings == TextureCompressionSettings::Normalmap);
    });
    CHECK(IsNear(project.Texel(BakedColorPath, 256, 100), BarkColor));
    CHECK(IsNear(project.Texel(BakedNormalPath, 256, 100), Color{128, 128, 255, 255}));
    CHECK(project.Shows(SheetMaterialPath, BakedColorPath));
    const AssetId color = project.Id(BakedColorPath);
    const AssetId material = project.Id(SheetMaterialPath);
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.barkSheets.Size() == 1 && graph.barkSheets[0].textures.Size() == 2);
        const PlantBarkRecord& record = graph.barkSheets[0];
        CHECK(record.node == sheet && record.material.asset == material);
        CHECK(record.textures[0].name.View() == "BaseColor" &&
              record.textures[0].texture.asset == color);
        CHECK(record.fingerprint != ContentHash{});
    });

    const uint32 writes = project.files.WriteCalls();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged &&
          project.Item(1).state == PlantExportState::Unchanged);
    CHECK(project.Item(0).textures == 2 && project.files.WriteCalls() == writes);
}

// 사람이 바꾼 설정은 다시 구워도 남는다. 그림의 뜻을 정하는 것은 되돌린다.
TEST(PlantBarkExport_KeepsTheSettingsOfTheTexture) {
    PlantBarkProject project("plant-bark-settings");
    REQUIRE(project.ready);
    (void)PutTree(project);
    project.Export(OakPath);
    project.Edit<Texture2D>(BakedColorPath, [](Texture2D& texture) noexcept {
        texture.maxTextureSize = 256;
        texture.lodGroup = TextureGroup::WorldSpecular;
        texture.srgb = 0;
        texture.compressionSettings = TextureCompressionSettings::HDR;
    });
    const AssetId color = project.Id(BakedColorPath);
    PlantExportOptions options;
    options.isForced = true;
    // 머티리얼은 이미 그 그림이라 쓰지 않는다.
    project.files.faults.readOnlyPath = "Content/Materials/Sheet.rasset";
    project.Reopen();
    project.Export(OakPath, options);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(project.Id(BakedColorPath) == color);
    project.Read<Texture2D>(BakedColorPath, [](const Texture2D& texture) noexcept {
        CHECK(texture.maxTextureSize == 256 && texture.lodGroup == TextureGroup::WorldSpecular);
        CHECK(texture.srgb == 1);
        CHECK(texture.compressionSettings == TextureCompressionSettings::Default);
    });
}

// 원본의 픽셀이 그대로여도 푸는 법이 바뀌면 다시 굽는다.
TEST(PlantBarkExport_NoticesWhatChangesThePicture) {
    PlantBarkProject project("plant-bark-changes");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);

    project.Edit<Texture2D>(ColorPath, [](Texture2D& texture) noexcept { texture.srgb = 0; });
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
    // 선형 200/255를 sRGB로 적은 것이다.
    CHECK(IsNear(project.Texel(BakedColorPath, 256, 100), Color{229, 168, 122, 255}));

    project.Edit<Texture2D>(NormalPath,
                            [](Texture2D& texture) noexcept { texture.flipGreenChannel = 1; });
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);

    // 머티리얼을 비우는 것은 그림을 바꾸지 않는다.
    project.EditSheet(tree, sheet, [](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.material.TryAssign(AssetId{}, StringView()));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged);

    project.EditSheet(tree, sheet, [](PlantBarkSheetSettings& settings) noexcept {
        settings.strips[0].padding = 0.2f;
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
}

// 초록을 뒤집은 원본은 뒤집어 굽는다.
TEST(PlantBarkExport_TurnsTheGreenOfTheSource) {
    PlantBarkProject project("plant-bark-green");
    REQUIRE(project.ready);
    constexpr StringView TiltedPath = "/Game/Materials/Tilted";
    project.AddImage(TiltedPath, Color{128, 200, 230, 255}, false);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.EditSheet(tree, sheet, [&](PlantBarkSheetSettings& settings) noexcept {
        CHECK(
            settings.strips[0].textures[1].texture.TryAssign(project.Id(TiltedPath), StringView()));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    const Color plain = project.Texel(BakedNormalPath, 256, 100);
    CHECK(plain.g > 190);
    project.Edit<Texture2D>(TiltedPath,
                            [](Texture2D& texture) noexcept { texture.flipGreenChannel = 1; });
    project.Reopen();
    project.Export(OakPath);
    const Color turned = project.Texel(BakedNormalPath, 256, 100);
    CHECK(IsNear(turned, Color{plain.r, static_cast<uint8>(255 - plain.g), plain.b, 255}));
}

// 그 채널이 없는 띠는 기본값이고 알린다.
TEST(PlantBarkExport_TellsAStripWithoutAChannel) {
    PlantBarkProject project("plant-bark-missing-channel");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.EditSheet(tree, sheet, [&](PlantBarkSheetSettings& settings) noexcept {
        settings.strips[0].width = 0.5f;
        settings.strips[0].padding = 0.0f;
        PlantBarkStrip second(settings.strips.GetAllocator());
        second.width = 0.5f;
        second.padding = 0.0f;
        project.AddTexture(second, PlantBarkChannel::Normal, NormalPath);
        CHECK(settings.strips.TryPushBack(Move(second)));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
    bool isTold = false;
    for (const String& warning : project.Item(0).warnings) {
        isTold = isTold || warning.View().Contains("strip 2 has no BaseColor");
    }

    CHECK(isTold);
    CHECK(IsNear(project.Texel(BakedColorPath, 128, 100), BarkColor));
    const Color empty = project.Texel(BakedColorPath, 384, 100);
    CHECK(empty.r == empty.g && empty.g == empty.b && !IsNear(empty, BarkColor));
}

// Custom 채널은 첫 원본의 압축을 따른다.
TEST(PlantBarkExport_ACustomChannelKeepsItsCompression) {
    PlantBarkProject project("plant-bark-custom");
    REQUIRE(project.ready);
    constexpr StringView MossPath = "/Game/Materials/Moss";
    constexpr StringView BakedMossPath = "/Game/Trees/Oak_Bark_Moss";
    project.AddImage(MossPath, Color{10, 20, 30, 255}, false);
    project.Edit<Texture2D>(MossPath, [](Texture2D& texture) noexcept {
        texture.compressionSettings = TextureCompressionSettings::Masks;
    });
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.EditSheet(tree, sheet, [&](PlantBarkSheetSettings& settings) noexcept {
        project.AddTexture(settings.strips[0], PlantBarkChannel::Custom, MossPath);
        CHECK(settings.strips[0].textures[2].customName.TryAssign("Moss"));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written && project.Item(0).textures == 3);
    CHECK(IsNear(project.Texel(BakedMossPath, 256, 100), Color{10, 20, 30, 255}));
    const auto compression = [&]() noexcept {
        TextureCompressionSettings found = TextureCompressionSettings::Default;
        project.Read<Texture2D>(BakedMossPath, [&](const Texture2D& texture) noexcept {
            found = texture.compressionSettings;
        });
        return found;
    };
    CHECK(compression() == TextureCompressionSettings::Masks);
    project.Edit<Texture2D>(MossPath, [](Texture2D& texture) noexcept {
        texture.compressionSettings = TextureCompressionSettings::Normalmap;
    });
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written &&
          compression() == TextureCompressionSettings::Normalmap);
}

// 메시와 그림의 경로가 겹치면 둘 다 만들지 않는다.
TEST(PlantBarkExport_RefusesAMeshWithTheNameOfATexture) {
    PlantBarkProject project("plant-bark-mesh-name");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Oak_Bark_BaseColor"));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    for (usize index = 0; index < 2; ++index) {
        CHECK(project.Item(index).state == PlantExportState::Failed &&
              project.Item(index).problem.View().Contains("makes the same asset"));
    }

    CHECK(!project.Has(BakedColorPath));
}

TEST(PlantBarkExport_MakesADeletedTextureAgain) {
    PlantBarkProject project("plant-bark-deleted");
    REQUIRE(project.ready);
    (void)PutTree(project);
    project.Export(OakPath);
    const AssetId color = project.Id(BakedColorPath);
    project.Delete(BakedColorPath);
    REQUIRE(!project.Has(BakedColorPath));
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(project.Id(BakedColorPath) == color && project.Shows(SheetMaterialPath, BakedColorPath));
}

// 더는 굽지 않는 채널의 그림은 지우지 않고 알린다.
TEST(PlantBarkExport_LeavesTheTextureOfADroppedChannel) {
    PlantBarkProject project("plant-bark-dropped");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);

    project.EditSheet(tree, sheet, [](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.strips[0].textures.TryRemoveAt(1));
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written && project.Item(0).textures == 1);
    REQUIRE(project.Item(0).warnings.Size() == 1);
    CHECK(project.Item(0).warnings[0].View().Contains("no longer used"));
    CHECK(project.Has(BakedNormalPath));
    project.Read<PlantGraph>(OakPath, [](const PlantGraph& graph) noexcept {
        REQUIRE(graph.barkSheets.Size() == 1);
        CHECK(graph.barkSheets[0].textures.Size() == 1);
    });
}

// 처음 굽기 전에도 볼 수 있고 아무것도 쓰지 않는다.
TEST(PlantBarkExport_CheckWritesNothing) {
    PlantBarkProject project("plant-bark-check");
    REQUIRE(project.ready);
    (void)PutTree(project);
    const uint32 writes = project.files.WriteCalls();
    PlantExportOptions options;
    options.isCheck = true;
    project.Export(OakPath, options);
    REQUIRE(project.items.Size() == 2);
    CHECK(project.Item(0).state == PlantExportState::Planned && project.Item(0).textures == 2);
    CHECK(project.Item(1).state == PlantExportState::Planned);
    CHECK(project.files.WriteCalls() == writes && !project.Has(BakedColorPath));

    project.Export(OakPath);
    project.Export(OakPath, options);
    CHECK(project.Item(0).state == PlantExportState::Unchanged &&
          project.Item(1).state == PlantExportState::Unchanged);
}

// 메시가 이미 있어 건너뛰면 그것만 쓰는 시트도 굽지 않는다.
TEST(PlantBarkExport_SkipsASheetNobodyExports) {
    PlantBarkProject project("plant-bark-skipped");
    REQUIRE(project.ready);
    PlantTree plain = project.Tree();
    (void)plain.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, plain);
    project.Export(OakPath);
    REQUIRE(project.Has(MeshPath));

    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
        settings.existingAsset = PlantExportPolicy::Skip;
    });
    project.Put(OakPath, tree);
    project.Export(OakPath);
    REQUIRE(project.items.Size() == 2);
    CHECK(project.Item(0).state == PlantExportState::Skipped &&
          project.Item(1).state == PlantExportState::Skipped);
    CHECK(!project.Has(BakedColorPath));
}

} // namespace rocks::test::plant_bark_export
