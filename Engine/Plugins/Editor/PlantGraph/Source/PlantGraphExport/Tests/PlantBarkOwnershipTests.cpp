// 구운 그림이 어느 그래프의 것인지 가리는 시험이다(Docs/Design/Foliage 20.9절 "에셋").
#include "PlantBarkProject.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <PlantGraph/PlantGraph.generated.h>

namespace rocks::test::plant_bark_ownership {

using namespace plant;
using namespace plant_export;

namespace {

constexpr StringView CopyPath = "/Game/Trees/Copy";
constexpr StringView CopyColorPath = "/Game/Trees/Copy_Bark_BaseColor";

void MakeStatic(PlantExportSettings& settings) noexcept {
    settings.meshType = PlantExportMeshType::Static;
}

// Oak의 시트의 기록을 CopyPath의 그래프에 그대로 넣는다. 그래프 에셋을 복사한 것과 같다.
void CopyRecord(PlantBarkProject& project) noexcept {
    const AssetId color = project.Id(BakedColorPath);
    const AssetId normal = project.Id(BakedNormalPath);
    const AssetId material = project.Id(SheetMaterialPath);
    Guid graph;
    Guid node;
    ContentHash fingerprint;
    project.Read<PlantGraph>(OakPath, [&](const PlantGraph& value) noexcept {
        REQUIRE(value.barkSheets.Size() == 1);
        graph = value.barkSheets[0].graph;
        node = value.barkSheets[0].node;
        fingerprint = value.barkSheets[0].fingerprint;
    });
    CHECK(graph == project.Id(OakPath).value);
    project.Edit<PlantGraph>(CopyPath, [&](PlantGraph& value) noexcept {
        Allocator& allocator = value.barkSheets.GetAllocator();
        PlantBarkRecord record(allocator);
        record.graph = graph;
        record.node = node;
        record.fingerprint = fingerprint;
        CHECK(record.material.TryAssign(material, StringView()));
        const auto add = [&](StringView name, AssetId texture) noexcept {
            PlantBakedTexture baked(allocator);
            CHECK(baked.name.TryAssign(name) && baked.texture.TryAssign(texture, StringView()));
            CHECK(record.textures.TryPushBack(Move(baked)));
        };
        add("BaseColor", color);
        add("Normal", normal);
        CHECK(value.barkSheets.TryPushBack(Move(record)));
    });
    project.Reopen();
}

} // namespace

// 기록을 남기지 못해도 다음에 제 그림인 줄 안다. 지문이 없으므로 다시 굽는다.
TEST(PlantBarkOwnership_AGraphWithoutARecordKnowsItsTextures) {
    PlantBarkProject project("plant-bark-no-record");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport(MakeStatic);
    project.Put(OakPath, tree);
    project.files.faults.readOnlyPath = "Content/Trees/Oak.rasset";
    project.Reopen();
    REQUIRE(project.ready);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
    REQUIRE(project.Item(0).warnings.Size() == 2);
    CHECK(project.Item(0).warnings[1].View().Contains("cannot keep a record"));
    project.Read<PlantGraph>(
        OakPath, [](const PlantGraph& graph) noexcept { CHECK(graph.barkSheets.IsEmpty()); });

    const AssetId color = project.Id(BakedColorPath);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written &&
          project.Id(BakedColorPath) == color);
    // 기록이 없어도 지워진 그림을 같은 번호로 만든다.
    project.Delete(BakedColorPath);
    project.files.faults.readOnlyPath = nullptr;
    project.Reopen();
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written &&
          project.Id(BakedColorPath) == color);
    CHECK(project.Shows(SheetMaterialPath, BakedColorPath));
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged);
}

// 복사한 그래프는 따라온 기록을 쓰지 않는다. 제 그림을 만들고, 함께 쓰는 머티리얼을 바꾸는 것을
// 알린다.
TEST(PlantBarkOwnership_ACopiedGraphMakesItsOwnTextures) {
    PlantBarkProject project("plant-bark-copy");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.Export(OakPath);
    const AssetId color = project.Id(BakedColorPath);
    project.Put(CopyPath, tree);
    CopyRecord(project);

    project.Export(CopyPath);
    CHECK(project.Item(0).state == PlantExportState::Written);
    CHECK(project.Has(CopyColorPath) && project.Id(BakedColorPath) == color);
    bool isTold = false;
    for (const String& warning : project.Item(0).warnings) {
        isTold = isTold || warning.View().Contains(BakedColorPath);
    }

    CHECK(isTold && project.Shows(SheetMaterialPath, CopyColorPath));
    const AssetId copy = project.Id(CopyPath);
    project.Read<PlantGraph>(CopyPath, [&](const PlantGraph& graph) noexcept {
        REQUIRE(graph.barkSheets.Size() == 1);
        CHECK(graph.barkSheets[0].graph == copy.value && graph.barkSheets[0].node == sheet);
    });

    // 원래 그래프의 그림이 있는 자리를 고르면 덮지 않는다.
    project.EditSheet(tree, sheet, [](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Oak_Bark"));
    });
    project.Put(CopyPath, tree);
    const uint32 writes = project.files.WriteCalls();
    project.Export(CopyPath);
    CHECK(project.Item(0).state == PlantExportState::Failed &&
          project.Item(0).problem.View().Contains(BakedColorPath));
    CHECK(project.files.WriteCalls() == writes);
}

// 채널이나 이름을 바꾸었다가 되돌려도 전에 구운 그림에 다시 굽는다.
TEST(PlantBarkOwnership_ReturnsToTexturesItBakedBefore) {
    PlantBarkProject project("plant-bark-return");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    const auto put = [&](auto&& fill) noexcept {
        project.EditSheet(tree, sheet, fill);
        project.Put(OakPath, tree);
        project.Export(OakPath);
        return project.Item(0).state == PlantExportState::Written;
    };
    CHECK(put([](PlantBarkSheetSettings&) noexcept {}));
    const AssetId color = project.Id(BakedColorPath);
    const AssetId normal = project.Id(BakedNormalPath);
    CHECK(put([](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.strips[0].textures.TryRemoveAt(1));
    }));
    CHECK(put([](PlantBarkSheetSettings&) noexcept {}) && project.Id(BakedNormalPath) == normal);
    CHECK(put([](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Renamed"));
    }));
    CHECK(project.Has("/Game/Trees/Renamed_BaseColor"));
    CHECK(put([](PlantBarkSheetSettings&) noexcept {}) && project.Id(BakedColorPath) == color);
}

// 건너뛸 노드만 쓰는 시트는 굽지 않으므로, 머티리얼과 경로가 같은 다른 시트를 막지 않는다.
TEST(PlantBarkOwnership_ASkippedSheetBlocksNobody) {
    PlantBarkProject project("plant-bark-skip-shared");
    REQUIRE(project.ready);
    PlantTree plain = project.Tree();
    (void)plain.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, plain);
    project.Export(OakPath);

    PlantTree skipped = project.Tree();
    const Guid sheet = project.AddSheet(skipped);
    project.EditSheet(skipped, sheet, [](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Shared"));
    });
    (void)skipped.AddExport([](PlantExportSettings& settings) noexcept {
        settings.existingAsset = PlantExportPolicy::Skip;
    });
    project.Put(OakPath, skipped);
    PlantTree tree = project.Tree();
    const Guid used = project.AddSheet(tree);
    project.EditSheet(tree, used, [](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.assetName.TryAssign("Shared"));
    });
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(CopyPath, tree);

    const AssetId graphs[] = {project.Id(OakPath), project.Id(CopyPath)};
    project.items.Clear();
    CHECK(ExportPlantGraphs(*project.service, &project.lock, graphs, {}, project.items));
    REQUIRE(project.items.Size() == 4);
    CHECK(project.Item(0).state == PlantExportState::Skipped &&
          project.Item(1).state == PlantExportState::Skipped);
    CHECK(project.Item(2).state == PlantExportState::Written &&
          project.Item(3).state == PlantExportState::Written);
    project.Reopen();
    CHECK(project.Has("/Game/Trees/Shared_BaseColor"));
}

} // namespace rocks::test::plant_bark_ownership
