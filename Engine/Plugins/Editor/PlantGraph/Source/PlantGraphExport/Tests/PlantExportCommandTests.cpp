// plant-export 명령의 시험이다(Docs/Design/Foliage 19.10절 "명령").
#include "../../../../../../Source/Developer/AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../Private/PlantExportArguments.h"
#include "PlantBarkProject.h"
#include "PlantExportProject.h"

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <Base/InitializerList.h>
#include <Core/Build/BuildInfo.h>
#include <PlantGraph/PlantGraphInstance.generated.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <PlantGraphExport/PlantExportCommand.h>
#include <ProductAssetHooks/ProductAssetHooks.h>

namespace rocks::test::plant_export_command {

using namespace plant;
using namespace plant_export;

namespace {

// 메모리에서 만든 프로젝트를 디스크에 옮겨 놓고 명령을 부른다.
struct CommandBench {
    explicit CommandBench(PlantExportProject& content) noexcept
        : project("plant-command"), emptyEngine("plant-command-engine"), captured(allocator) {
        context.allocator = &allocator;
        context.modules = &ProcessModules();
        context.typeHooks.registerHooks = &RegisterProductTypeHooks;
        // 내보내기가 만드는 타입의 모듈까지 함께 시작한다.
        context.typeModule = "PlantGraphExport";
        context.engineDirectory = emptyEngine.root.Root();
        ready = project.ready && emptyEngine.ready;
        for (const StringView folder :
             {"Content", "Content/Materials", "Content/Leaves", "Content/Trees", "Content/Empty"}) {
            ready = ready && project.MakeDirectory(folder);
        }

        for (usize index = 0; index < content.files.NodeCount(); ++index) {
            const StringView name = content.files.NodeName(index);
            if (name.EndsWith(".rasset")) {
                const Span<const uint8> bytes = content.files.Bytes(name);
                ready = ready && project.WriteFile(
                                     name, StringView(reinterpret_cast<const char*>(bytes.Data()),
                                                      bytes.Size()));
            }
        }
    }

    template <usize Count>
    int32 Run(const StringView (&given)[Count]) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        String root(allocator);
        Array<StringView> args(allocator);
        CHECK(root.TryAssign("--project=") && root.TryAppend(project.root.Root()));
        CHECK(args.TryAppend(Span<const StringView>(given)) && args.TryPushBack(root.View()));
        CommandletOutput output = captured.Output();
        auto code = commandlet_host::RunPlantExportCommand(&context, args.View(), output);
        return code ? code.Value() : -1;
    }

    bool Says(StringView text) noexcept {
        return StringView(captured.out.View()).Contains(text);
    }

    bool Complains(StringView text) noexcept {
        return StringView(captured.error.View()).Contains(text);
    }

    SystemAllocator allocator;
    commandlet_test::CommandScene project;
    // 진짜 엔진 폴더의 에셋과 캐시를 쓰지 않는다.
    commandlet_test::CommandScene emptyEngine;
    commandlet_test::Captured captured;
    commandlet_host::AssetCommandContext context;
    bool ready = false;
};

} // namespace

TEST(PlantExportCommand_ReadsItsArguments) {
    SystemAllocator allocator;
    const auto reads = [&](Span<const StringView> args) noexcept {
        PlantExportArguments arguments(allocator);
        auto parsed = ParsePlantExportArguments(args, arguments);
        return parsed && parsed.Value();
    };
    const StringView good[] = {"/Game/A", "--force", "--check", "--project=D:/P", "--wait=3", "/B"};
    PlantExportArguments arguments(allocator);
    auto parsed = ParsePlantExportArguments(good, arguments);
    REQUIRE(parsed && parsed.Value());
    CHECK(arguments.sources.Size() == 2 && arguments.sources[1] == "/B");
    CHECK(arguments.isForced && arguments.isCheck && arguments.project == "D:/P" &&
          arguments.wait == "3");

    const StringView onlyFlag[] = {"--force"};
    const StringView twice[] = {"/A", "--force", "--force"};
    const StringView unknown[] = {"/A", "--forced"};
    const StringView emptyValue[] = {"/A", "--project="};
    const StringView badWait[] = {"/A", "--wait=soon"};
    CHECK(!reads({}) && !reads(onlyFlag) && !reads(twice) && !reads(unknown) &&
          !reads(emptyValue) && !reads(badWait));
}

// 폴더의 그래프를 모두 내보낸다. 하나가 실패해도 나머지를 쓰고 종료 코드로 알린다.
TEST(PlantExportCommand_ExportsAFolder) {
    PlantExportProject content("plant-command-content", build::CurrentEngineVersion());
    REQUIRE(content.ready);
    PlantTree good = content.Tree();
    (void)good.AddExport([](PlantExportSettings&) noexcept {});
    content.Put(OakPath, good);
    content.Put("/Game/Trees/Plain", content.Tree());
    CommandBench bench(content);
    REQUIRE(bench.ready);

    // 보기만 하면 쓰지 않는다.
    CHECK(bench.Run({"/Game/Trees", "--check"}) == 0);
    CHECK(bench.Says("would export: /Game/Trees/Oak -> /Game/Trees/Oak_Mesh ("));
    CHECK(bench.Says("nothing to export: /Game/Trees/Plain has no Export node"));
    CHECK(bench.Says("1 to export, 0 unchanged or skipped, 0 failed"));
    CHECK(!bench.project.Exists("Content/Trees/Oak_Mesh.rasset"));

    CHECK(bench.Run({"/Game/Trees/"}) == 0);
    CHECK(bench.Says("1 exported, 0 unchanged or skipped, 0 failed"));
    CHECK(bench.project.Exists("Content/Trees/Oak_Mesh.rasset") &&
          bench.project.Exists("Content/Trees/Oak_Mesh_Skeleton.rasset"));
    CHECK(bench.Run({OakPath}) == 0 && bench.Says("unchanged: /Game/Trees/Oak ->"));
    CHECK(bench.Run({OakPath, "--force"}) == 0 && bench.Says("exported: /Game/Trees/Oak ->"));
}

// 폴더의 인스턴스도 그래프처럼 내보낸다.
TEST(PlantExportCommand_ExportsAnInstance) {
    PlantExportProject content("plant-command-instance", build::CurrentEngineVersion());
    REQUIRE(content.ready);
    PlantTree tree = content.Tree();
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    content.Put(OakPath, tree);
    const AssetId graph = content.Id(OakPath);
    content.Make("/Game/Trees/Tall", GeneratedType<PlantGraphInstance>::Id());
    content.Edit<PlantGraphInstance>("/Game/Trees/Tall", [&](PlantGraphInstance& value) noexcept {
        CHECK(value.graph.TryAssign(graph, StringView()));
    });
    CommandBench bench(content);
    REQUIRE(bench.ready);
    CHECK(bench.Run({"/Game/Trees"}) == 0);
    CHECK(bench.Says("exported: /Game/Trees/Oak -> /Game/Trees/Oak_Mesh ("));
    CHECK(bench.Says("exported: /Game/Trees/Tall -> /Game/Trees/Tall_Mesh ("));
    CHECK(bench.Says("2 exported, 0 unchanged or skipped, 0 failed"));
}

// 메시가 쓰는 시트를 먼저 굽고 한 줄로 알린다. 내보낸 에셋의 수에는 넣지 않는다.
TEST(PlantExportCommand_BakesTheBarkSheet) {
    PlantBarkProject content("plant-command-sheet", build::CurrentEngineVersion());
    REQUIRE(content.ready);
    PlantTree tree = content.Tree();
    (void)content.AddSheet(tree);
    (void)tree.AddExport([](PlantExportSettings&) noexcept {});
    content.Put(OakPath, tree);
    CommandBench bench(content);
    REQUIRE(bench.ready);
    constexpr StringView Line = ": /Game/Trees/Oak -> /Game/Trees/Oak_Bark (2 textures)";

    CHECK(bench.Run({OakPath, "--check"}) == 0);
    CHECK(bench.Says("would bake") && bench.Says(Line));
    CHECK(bench.Says("1 to export, 0 unchanged or skipped, 0 failed"));
    CHECK(!bench.project.Exists("Content/Trees/Oak_Bark_BaseColor.rasset"));

    CHECK(bench.Run({OakPath}) == 0 && bench.Says("baked") && bench.Says(Line));
    CHECK(bench.Says("1 exported, 0 unchanged or skipped, 0 failed"));
    CHECK(bench.project.Exists("Content/Trees/Oak_Bark_BaseColor.rasset"));
    CHECK(bench.Run({OakPath}) == 0 && bench.Says("unchanged") && bench.Says(Line));
}

TEST(PlantExportCommand_GoesOnAndTellsWhatFailed) {
    PlantExportProject content("plant-command-failing", build::CurrentEngineVersion());
    REQUIRE(content.ready);
    PlantTree bad = content.Tree();
    bad.SetLeaf(AssetId{Guid{7, 7}});
    (void)bad.AddExport([](PlantExportSettings&) noexcept {});
    content.Put("/Game/Trees/Bad", bad);
    PlantTree good = content.Tree();
    (void)good.AddExport([](PlantExportSettings&) noexcept {});
    content.Put(OakPath, good);
    CommandBench bench(content);
    REQUIRE(bench.ready);
    CHECK(bench.Run({"/Game/Trees"}) == 1);
    CHECK(bench.Says("failed: /Game/Trees/Bad: ") && bench.Says("exported: /Game/Trees/Oak ->"));
    CHECK(bench.Says("1 exported, 0 unchanged or skipped, 1 failed"));

    CHECK(bench.Run({"/Game/Empty"}) == 1 && !bench.captured.error.IsEmpty());
    CHECK(bench.Run({"/Game/Leaves"}) == 1 && bench.Complains("no folder with plant graphs"));
    CHECK(bench.Run({BarkPath}) == 1 && bench.Says("failed: /Game/Materials/Bark"));
    CHECK(bench.Run({"/Game/Trees", "--unknown"}) == 2 && bench.Complains("usage: plant-export"));
}

} // namespace rocks::test::plant_export_command
