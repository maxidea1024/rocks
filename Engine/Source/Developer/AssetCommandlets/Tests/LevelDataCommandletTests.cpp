#include "AssetCommandletTestSupport.h"

#include <AssetCommandlets/AssetEditCommandlet.h>
#include <AssetCommandlets/LevelDataCommandlet.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/SystemAllocator.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <TestSupport/Test.h>

// level-data-drop 명령 시험이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.3절 열기 5 —
// TNR13a): 사용법 위반(대상 없음·대상 둘·모드 없음·모드 둘·--path= 빠짐·빈 --entity=·Guid가
// 아님·같은 옵션 둘·모르는 옵션)은 2와 사용법, 도움말은 0, 대상 해석 실패(AssetId가 아님·색인에
// 없는 경로)와 레벨이 아닌 패키지는 1과 실패 줄이다. 성공 길은 등록되지 않은 형의 행 둘을 가진
// 레벨로 본다(건너뛴 노드가 없어 대조 실패다). 행 대조·버리기의 세부는 LevelEditing_ComponentData*
// 시험이 본다.
using namespace rocks;
namespace level_data_commandlet_tests_file {

using namespace rocks::commandlet_host;
using namespace rocks::commandlet_test;

namespace {

struct LevelDataRun {
    LevelDataRun(Allocator& allocator, ImporterState& state) noexcept : captured(allocator) {
        context.allocator = &allocator;
        context.modules = &test::ProcessModules();
        context.typeModule = "AssetTestFixtures";
        context.importers.registerImporters = &RegisterTestImporters;
        context.importers.state = &state;
    }

    int32 Call(Result<int32> (*command)(void*, Span<const StringView>, CommandletOutput&),
               Span<const StringView> args) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        CommandletOutput output = captured.Output();
        auto ran = command(&context, args, output);
        return ran ? ran.Value() : -1;
    }

    int32 Drop(Span<const StringView> args) noexcept {
        return Call(&RunLevelDataDropCommand, args);
    }

    AssetCommandContext context;
    Captured captured;
};

// 행 시험 레벨의 id다.
const AssetId RowLevelId{Guid{0x4c44524f50000000ull, 1}};
// 행 시험 레벨의 Actor entity다(레벨에는 없다 — 행은 모두 대조에 실패한다).
constexpr Guid RowEntity{0x4c44524f50000000ull, 0x77};
// 등록되지 않은 형이다(건너뛴 노드가 없으니 대조 실패다).
constexpr Guid RowType{0x4c44524f50000000ull, 0x99};
// 행 시험 레벨의 두 번째 행 subPath다.
constexpr StringView RowPart = "Part";

Result<void> RegisterLevelDataHooks(void*, AssetTypeHookTable& table,
                                    Array<AssetTypeHookRegistration>& tokens) noexcept {
    auto registered = RegisterLevelAssetHooks(table);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    return tokens.TryPushBack(Move(registered.Value()));
}

// RowEntity의 Actor 자신 행과 RowPart 행(0 byte, RowType)을 둔다(WriteSaveFields user 없음).
Result<void> WriteLevelDataRows(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle asset, void*) noexcept {
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    Array<LevelComponentData>& rows = pointer.Value()->componentData;
    const StringView paths[] = {StringView(), RowPart};
    for (const StringView path : paths) {
        LevelComponentData row(rows.GetAllocator());
        row.entity = RowEntity;
        row.type = RowType;
        row.hash = ContentHasher::Hash(Span<const uint8>());
        if (auto assigned = row.subPath.TryAssign(path); !assigned) {
            return assigned;
        }

        if (auto pushed = rows.TryPushBack(Move(row)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// project에 /Game/Maps/Rows 레벨(행 둘)을 만들어 저장한다(쓰기 잠금은 끝나면 푼다).
bool SaveRowLevel(LevelDataRun& run, Allocator& allocator, StringView project) noexcept {
    EditSession session(run.context);
    Result<int32> failure = Result<int32>::Success(1);
    CommandletOutput output = run.captured.Output();
    if (!OpenSession(output, allocator, "level-data-test", project, StringView(), StringView(),
                     true, session, failure)) {
        return false;
    }

    EditorPackageSet& set = session.service->Packages();
    auto path = ParseLogicalPath(allocator, "/Game/Maps/Rows");
    return path && NewLevelAsset(allocator, set, session.types.Types(), path.Value(), RowLevelId) &&
           set.WriteSaveFields(RowLevelId, &WriteLevelDataRows, nullptr) &&
           set.Save(RowLevelId, session.lock, EditorSaveOptions{});
}

} // namespace

TEST(LevelDataDropCommand_UsageAndTargets) {
    SystemAllocator allocator;
    ImporterState state;
    LevelDataRun run(allocator, state);
    constexpr StringView Usage = "usage: level-data-drop";
    const StringView none[] = {"--mismatched"};
    const StringView twoLevels[] = {"/Game/A", "/Game/B", "--mismatched"};
    const StringView noMode[] = {"/Game/A"};
    const StringView bothModes[] = {"/Game/A", "--mismatched", "--entity=1-2", "--path="};
    const StringView mismatchedTwice[] = {"/Game/A", "--mismatched", "--mismatched"};
    const StringView noPath[] = {"/Game/A", "--entity=00000000000000010000000000000002"};
    const StringView emptyEntity[] = {"/Game/A", "--entity=", "--path="};
    const StringView notGuid[] = {"/Game/A", "--entity=xyz", "--path="};
    const StringView pathTwice[] = {"/Game/A", "--entity=00000000000000010000000000000002",
                                    "--path=", "--path=A"};
    const StringView unknown[] = {"/Game/A", "--mismatched", "--force"};
    const StringView helpAndMore[] = {"--help", "/Game/A"};
    const Span<const StringView> usages[] = {Span<const StringView>(),
                                             none,
                                             twoLevels,
                                             noMode,
                                             bothModes,
                                             mismatchedTwice,
                                             noPath,
                                             emptyEntity,
                                             notGuid,
                                             pathTwice,
                                             unknown,
                                             helpAndMore};
    for (const Span<const StringView> args : usages) {
        CHECK(run.Drop(args) == 2);
        CHECK(StringView(run.captured.error.View()).StartsWith(Usage) &&
              run.captured.out.IsEmpty());
    }

    const StringView help[] = {"--help"};
    CHECK(run.Drop(help) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith(Usage) && run.captured.error.IsEmpty());

    CommandScene scene("level-data-drop");
    REQUIRE(scene.ready);
    REQUIRE(scene.WriteFile("Rock.trock", "value=1"));
    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char source[512] = {};
    FixedStringBuilder sourcePath{Span<char>(source)};
    REQUIRE(sourcePath.TryAppendFormat("{}/Rock.trock", scene.root.Root()));
    const StringView import[] = {"/Game/Rock", sourcePath.View(), projectOption.View()};
    REQUIRE(run.Call(&RunAssetImportCommand, import) == 0);

    // AssetId가 아닌 대상·색인에 없는 경로·레벨이 아닌 패키지는 실패 줄이다.
    const StringView notId[] = {"0", "--mismatched", projectOption.View()};
    CHECK(run.Drop(notId) == 1);
    CHECK(StringView(run.captured.error.View()).StartsWith("level-data-drop: InvalidPath: 0"));
    const StringView missing[] = {"/Game/None", "--mismatched", projectOption.View()};
    CHECK(run.Drop(missing) == 1);
    CHECK(StringView(run.captured.error.View()).Contains("/Game/None: no package"));
    const StringView rock[] = {"/Game/Rock", "--mismatched", projectOption.View()};
    CHECK(run.Drop(rock) == 1);
    CHECK(StringView(run.captured.error.View()).StartsWith("level-data-drop: TypeMismatch: "));
    const StringView rockRow[] = {"/Game/Rock", "--entity=00000000000000010000000000000002",
                                  "--path=", projectOption.View()};
    CHECK(run.Drop(rockRow) == 1);
    CHECK(StringView(run.captured.error.View()).StartsWith("level-data-drop: TypeMismatch: "));
    CHECK(run.captured.out.IsEmpty());
}

// 성공 길: --entity=·--path=가 그 행 하나를, --mismatched가 남은 대조 실패 행을 버리고
// 저장한다(버린 행마다 `<entity> '<path>'`와 끝 줄). 버릴 행이 없으면 그 줄과 0이고, 없는 행 지정은
// NotFound 1이다.
TEST(LevelDataDropCommand_DropsRows) {
    SystemAllocator allocator;
    ImporterState state;
    LevelDataRun run(allocator, state);
    // 레벨 타입 모듈만 쓴다(시험 임포터의 출력 타입이 없으니 임포터는 걸지 않는다).
    run.context.typeModule = "LevelAssets";
    run.context.importers = AssetImporterSetup{};
    run.context.typeHooks.registerHooks = &RegisterLevelDataHooks;
    CommandScene scene("level-data-drop-rows");
    REQUIRE(scene.ready);
    REQUIRE(SaveRowLevel(run, allocator, scene.root.Root()));

    char project[512] = {};
    FixedStringBuilder projectOption{Span<char>(project)};
    REQUIRE(projectOption.TryAppendFormat("--project={}", scene.root.Root()));
    char entity[128] = {};
    FixedStringBuilder entityOption{Span<char>(entity)};
    REQUIRE(entityOption.TryAppendFormat("--entity={}", RowEntity));
    char part[256] = {};
    FixedStringBuilder partLine{Span<char>(part)};
    REQUIRE(partLine.TryAppendFormat("{} '{}'\n", RowEntity, RowPart));
    char self[256] = {};
    FixedStringBuilder selfLine{Span<char>(self)};
    REQUIRE(selfLine.TryAppendFormat("{} ''\n", RowEntity));

    const StringView one[] = {"/Game/Maps/Rows", entityOption.View(), "--path=Part",
                              projectOption.View()};
    CHECK(run.Drop(one) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith(partLine.View()) &&
          StringView(run.captured.out.View())
              .Contains("level-data-drop: dropped 1 rows from "
                        "/Game/Maps/Rows"));
    CHECK(run.captured.error.IsEmpty());

    // 이미 버린 행은 NotFound다(남은 행은 그대로).
    CHECK(run.Drop(one) == 1);
    CHECK(StringView(run.captured.error.View()).StartsWith("level-data-drop: NotFound: "));
    CHECK(run.captured.out.IsEmpty());

    const StringView mismatched[] = {"/Game/Maps/Rows", "--mismatched", projectOption.View()};
    CHECK(run.Drop(mismatched) == 0);
    CHECK(StringView(run.captured.out.View()).StartsWith(selfLine.View()) &&
          StringView(run.captured.out.View()).Contains("dropped 1 rows from"));
    CHECK(run.captured.error.IsEmpty());

    CHECK(run.Drop(mismatched) == 0);
    CHECK(StringView(run.captured.out.View()) ==
          "level-data-drop: no mismatched rows in /Game/Maps/Rows\n");
    CHECK(run.captured.error.IsEmpty());
}

} // namespace level_data_commandlet_tests_file
