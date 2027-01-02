// 시트를 굽다 실패할 때 남는 것의 시험이다(Docs/Design/Foliage 20.9절 "에셋").
#include "PlantBarkProject.h"

#include <Base/InitializerList.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <Texture/Texture.generated.h>

namespace rocks::test::plant_bark_failure {

using namespace plant;
using namespace plant_export;

namespace {

constexpr uint32 StopLimit = 200;

// 시트와 메시가 모두 실패하고 프로젝트가 그대로인지다.
bool LeavesNothing(PlantBarkProject& project, StringView reason) noexcept {
    const usize files = project.AssetCount();
    const uint32 writes = project.files.WriteCalls();
    project.Export(OakPath);
    return project.items.Size() == 2 && project.Item(0).state == PlantExportState::Failed &&
           project.Item(0).problem.View().Contains(reason) &&
           project.Item(1).state == PlantExportState::Failed &&
           project.Item(1).problem.View().Contains("bark sheet") && project.AssetCount() == files &&
           project.files.WriteCalls() == writes;
}

} // namespace

TEST(PlantBarkFailure_BadSheetsChangeNothing) {
    PlantBarkProject project("plant-bark-bad");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    const Guid sheet = project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    const auto put = [&](auto&& fill) noexcept {
        project.EditSheet(tree, sheet, fill);
        project.Put(OakPath, tree);
    };

    put([](PlantBarkSheetSettings& settings) noexcept { settings.strips.Clear(); });
    CHECK(LeavesNothing(project, "strip"));
    put([&](PlantBarkSheetSettings& settings) noexcept {
        project.AddTexture(settings.strips[0], PlantBarkChannel::Normal, NormalPath);
    });
    CHECK(LeavesNothing(project, "(strip 1)"));
    put([](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.strips[0].textures[1].texture.TryAssign(AssetId{Guid{7, 7}}, StringView()));
    });
    CHECK(LeavesNothing(project, "the Normal texture of strip 1"));
    put([](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.material.TryAssign(AssetId{Guid{7, 8}}, StringView()));
    });
    CHECK(LeavesNothing(project, "cannot use the material"));
    // 부모가 없는 머티리얼과 인스턴스가 아닌 것이다.
    put([&](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.material.TryAssign(project.Id(BarkPath), StringView()));
    });
    CHECK(LeavesNothing(project, "cannot use the material"));
    put([](PlantBarkSheetSettings& settings) noexcept {
        CHECK(settings.folder.TryAssign("Nowhere"));
    });
    CHECK(LeavesNothing(project, ""));
}

// 굽지 않은 에셋이 그 자리에 있으면 덮지 않는다.
TEST(PlantBarkFailure_NeverReplacesAnotherAsset) {
    PlantBarkProject project("plant-bark-foreign");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    project.AddImage(BakedNormalPath, Color{1, 2, 3, 255}, false);
    project.Reopen();
    CHECK(LeavesNothing(project, BakedNormalPath));
    CHECK(project.Texel(BakedNormalPath, 0, 0).b == 3);
}

// 메시가 실패해도 구운 시트와 그 기록은 남는다.
TEST(PlantBarkFailure_AFailedMeshKeepsTheSheet) {
    PlantBarkProject project("plant-bark-mesh-fails");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    tree.SetLeaf(AssetId{Guid{7, 7}});
    project.Put(OakPath, tree);
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Written &&
          project.Item(1).state == PlantExportState::Failed);
    CHECK(project.Has(BakedColorPath) && !project.Has("/Game/Trees/Oak_Mesh"));
    project.Export(OakPath);
    CHECK(project.Item(0).state == PlantExportState::Unchanged &&
          project.Item(1).state == PlantExportState::Failed);
}

// 취소하면 호출이 실패하고 아무것도 남지 않는다.
TEST(PlantBarkFailure_CancellingLeavesNothing) {
    PlantBarkProject project("plant-bark-cancel");
    REQUIRE(project.ready);
    PlantTree tree = project.Tree();
    (void)project.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    project.Put(OakPath, tree);
    auto source = CancelSource::Create(project.env.allocator);
    REQUIRE(source);
    source.Value().Cancel();
    PlantExportOptions options;
    options.cancel = source.Value().Token();
    const usize files = project.AssetCount();
    const AssetId id = project.Id(OakPath);
    auto cancelled =
        ExportPlantGraphs(*project.service, &project.lock, {&id, 1}, options, project.items);
    CHECK(!cancelled && cancelled.Error() == ErrorCode::Cancelled);
    CHECK(project.AssetCount() == files);
}

// 저장이 어디서 멈추든 다음에 내보내면 온전해진다.
TEST(PlantBarkFailure_RecoversAfterAFailedSave) {
    for (const bool isNew : {true, false}) {
        bool isDone = false;
        for (uint32 stop = 1; stop < StopLimit && !isDone; stop += 3) {
            PlantBarkProject project("plant-bark-save");
            REQUIRE(project.ready);
            PlantTree tree = project.Tree();
            const Guid sheet = project.AddSheet(tree);
            // 스킨 메시는 기록이 없으면 스켈레톤이 제 것인 줄 모른다.
            (void)tree.AddExport([](PlantExportSettings& settings) noexcept {
                settings.meshType = PlantExportMeshType::Static;
            });
            project.Put(OakPath, tree);
            if (!isNew) {
                project.Export(OakPath);
                project.EditSheet(tree, sheet, [](PlantBarkSheetSettings& settings) noexcept {
                    settings.strips[0].tilesAlong = 3;
                });
                project.Put(OakPath, tree);
            }

            project.files.faults.failWriteCall = project.files.WriteCalls() + stop;
            project.Export(OakPath);
            project.files.faults.failWriteCall = 0;
            isDone = project.Item(0).state == PlantExportState::Written &&
                     project.Item(1).state != PlantExportState::Failed &&
                     project.Item(1).warnings.IsEmpty();
            // 그래프의 기록을 남기지 못했어도 그렇다.
            project.Export(OakPath);
            CHECK(project.Item(0).state == PlantExportState::Written ||
                  project.Item(0).state == PlantExportState::Unchanged);
            CHECK(project.Shows(SheetMaterialPath, BakedColorPath));
            project.Export(OakPath);
            CHECK(project.Item(0).state == PlantExportState::Unchanged &&
                  project.Item(1).state == PlantExportState::Unchanged);
        }

        CHECK(isDone);
    }
}

} // namespace rocks::test::plant_bark_failure
