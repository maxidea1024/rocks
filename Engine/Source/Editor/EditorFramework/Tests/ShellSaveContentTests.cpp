#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellFolderSaving.h"
#include "../Private/Shell/ShellSaveContent.h"

#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/AssetPreSaveHooks.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <World/World.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextShaper.h>

// Save Content 물음 시험이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.10절 10 ST8d2c): dirty
// 패키지 행(이름·색인 경로), 고른 것만 저장, 닫힌 패키지 저장은 그 id와 오류를 돌려주고 앞 저장은
// 남긴다, 저장 전 hook을 거친다(MaterialEditor 5.4절). 대화상자 흐름은 RocksStrata self-test가
// 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_save_content_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetOperationReport;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::SaveContentFailure;
using editor::SaveContentRow;
using editor::ShellAssetEditing;
using editor::ShellFolderSaving;
using editor::ShellSaveContent;

namespace {

constexpr uint64 FirstSaveContentId = 3290;
constexpr uint64 SecondSaveContentId = 3291;
constexpr StringView FirstSaveContentPath = "/Game/SaveContent/First";
constexpr StringView SecondSaveContentPath = "/Game/SaveContent/Second";
// 폴더 이름 앞부분만 같은 형제(Save All 대상 밖)와 레벨이다.
constexpr uint64 PrefixSaveContentId = 3292;
constexpr StringView PrefixSaveContentPath = "/Game/SaveContentOther/Third";
constexpr StringView LevelSaveContentPath = "/Game/Maps/SaveAllLevel";

const SaveContentRow* FindSaveContentRow(const Array<SaveContentRow>& rows, uint64 id) noexcept {
    for (const SaveContentRow& row : rows) {
        if (row.id == FixedId(id)) {
            return &row;
        }
    }

    return nullptr;
}

} // namespace

TEST(ShellSaveContent_CollectsAndSavesSelected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-save-content-project", "shell-save-content-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved(FirstSaveContentPath, FirstSaveContentId));
    REQUIRE(scene.CreateSaved(SecondSaveContentPath, SecondSaveContentId));
    EditorPackageSet& set = scene.session.Packages();

    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    ShellAssetEditing editing(env.allocator, scene.session, levels);
    REQUIRE(editing.Start());
    ShellSaveContent content(env.allocator, editing, SharedPtr<ui::TextShaper>());

    // 깨끗하면 행이 없다.
    Array<SaveContentRow> rows(env.allocator);
    CHECK(!content.HasDirty());
    REQUIRE(content.CollectRows(rows));
    CHECK(rows.IsEmpty());

    // dirty 둘은 행 둘이다(이름과 색인 경로).
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    REQUIRE(set.MarkDirty(FixedId(SecondSaveContentId)));
    CHECK(content.HasDirty());
    REQUIRE(content.CollectRows(rows));
    REQUIRE(rows.Size() == 2);
    const SaveContentRow* first = FindSaveContentRow(rows, FirstSaveContentId);
    REQUIRE(first != nullptr);
    CHECK(first->name.View() == "First" && first->path.View() == FirstSaveContentPath);

    // 고른 것만 저장한다.
    const AssetId chosen[] = {FixedId(FirstSaveContentId)};
    SaveContentFailure failure;
    REQUIRE(content.SaveSelected(chosen, &failure));
    CHECK(!set.Find(FixedId(FirstSaveContentId))->dirty);
    CHECK(set.Find(FixedId(SecondSaveContentId))->dirty);
    rows.Clear();
    REQUIRE(content.CollectRows(rows));
    CHECK(rows.Size() == 1 && FindSaveContentRow(rows, SecondSaveContentId) != nullptr);

    // 닫힌 패키지 저장은 첫 실패에서 멈추고 그 id를 돌려준다. 앞에서 저장한 것은 저장된 채다.
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    REQUIRE(set.Close(FixedId(SecondSaveContentId)));
    const AssetId both[] = {FixedId(FirstSaveContentId), FixedId(SecondSaveContentId)};
    auto saved = content.SaveSelected(both, &failure);
    CHECK(!saved && failure.id == FixedId(SecondSaveContentId) && failure.error == saved.Error());
    CHECK(!set.Find(FixedId(FirstSaveContentId))->dirty);
}

// 저장하지 못한 까닭의 글은 먼저 저장할 에셋이 있을 때와 없을 때가 다르다.
TEST(ShellSaveContent_FailureText) {
    const SaveContentFailure failure{
        .id = FixedId(FirstSaveContentId), .error = ErrorCode::NotFound, .diagnostic = {}};
    SystemAllocator allocator;
    const auto shows = [&](StringView first, StringView start) noexcept {
        StringBuilder<> expected(allocator);
        CHECK(expected.TryAppendFormat("{} ({}, {}).", start, ErrorCodeName(failure.error),
                                       AssetDiagnosticName(failure.diagnostic.code)));
        SourceTextContextProvider source;
        const auto shown =
            ResolveText(SaveContentFailureText("/Game/A", first, failure), source.Acquire());
        return shown && shown.Value().value.View() == expected.View();
    };
    CHECK(shows("", "/Game/A could not be saved"));
    CHECK(shows("/Game/B", "/Game/A could not be saved. /Game/B must be saved first, but it could "
                           "not be saved"));
}

// Save Content 저장도 저장 전 hook 표를 거친다(MaterialEditor 5.4절 — 셸 저장 경로): 대표 객체
// 타입의 hook이 한 번 불리고, 실패하면 그 id·오류로 멈춰 패키지는 dirty로 남는다. 성공하면 dirty가
// 지워진다.
TEST(ShellSaveContent_RunsPreSaveHook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-save-presave-project", "shell-save-presave-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved(FirstSaveContentPath, FirstSaveContentId));
    EditorPackageSet& set = scene.session.Packages();

    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    editor::AssetPreSaveHooks preSave(env.allocator);
    usize calls = 0;
    ErrorCode fail = ErrorCode::CorruptData;
    auto token = preSave.Register(GeneratedType<EditableAsset>::Id(),
                                  editor::AssetPreSaveHook::CreateLambda(
                                      [&calls, &fail](const editor::AssetPreSaveArgs&) noexcept {
                                          ++calls;
                                          return fail == ErrorCode::None
                                                     ? Result<void>::Success()
                                                     : Result<void>::Failure(fail);
                                      }));
    REQUIRE(token);
    {
        ShellAssetEditing editing(env.allocator, scene.session, levels, &preSave);
        REQUIRE(editing.Start());
        ShellSaveContent content(env.allocator, editing, SharedPtr<ui::TextShaper>());
        REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
        const AssetId chosen[] = {FixedId(FirstSaveContentId)};
        SaveContentFailure failure;
        auto saved = content.SaveSelected(chosen, &failure);
        CHECK(!saved && saved.Error() == ErrorCode::CorruptData);
        CHECK(failure.id == FixedId(FirstSaveContentId) && failure.error == ErrorCode::CorruptData);
        CHECK(calls == 1 && set.Find(FixedId(FirstSaveContentId))->dirty);
        fail = ErrorCode::None;
        REQUIRE(content.SaveSelected(chosen, &failure));
        CHECK(calls == 2 && !set.Find(FixedId(FirstSaveContentId))->dirty);
    }

    token.Value().Reset();
}

// 폴더 Save All(36장 36.3절 13 PA1c2): 폴더 아래 dirty 에셋만 저장한다(형제 폴더·이름이 앞부분만
// 같은 폴더는 남는다, 대소문자 무시). 깨끗하면 HasDirtyUnder 거짓·SaveUnder 참. dirty 레벨이 그
// 아래면 레벨 저장 콜백을 부르고, 밖이면 부르지 않는다. 에셋 편집이 없으면(content null)
// 레벨만이다. 레벨 저장 실패·저장 콜백 없음은 거짓이다. 에셋이 레벨보다 먼저이고, 읽기 전용
// 레벨은 대상이 아니며, 패키지 경로가 폴더 자신이면 그 아래가 아니다.
TEST(ShellFolderSaving_SavesUnderFolders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-folder-saving-project", "shell-folder-saving-engine");
    REQUIRE(RegisterWorldTypes(env.modules) && RegisterLevelAssetsTypes(env.modules));
    REQUIRE(scene.Prepare(env, nullptr) && RegisterLevelAssetHooks(scene.hooks) && scene.Open(env));
    REQUIRE(scene.CreateSaved(FirstSaveContentPath, FirstSaveContentId));
    REQUIRE(scene.CreateSaved(SecondSaveContentPath, SecondSaveContentId));
    REQUIRE(scene.CreateSaved(PrefixSaveContentPath, PrefixSaveContentId));
    EditorPackageSet& set = scene.session.Packages();

    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    ShellAssetEditing editing(env.allocator, scene.session, levels);
    REQUIRE(editing.Start());
    ShellSaveContent content(env.allocator, editing, SharedPtr<ui::TextShaper>());
    usize levelSaves = 0;
    ShellFolderSaving saving(
        env.allocator, &content, levels,
        ShellFolderSaving::SaveLevelCallback::CreateLambda([&levelSaves]() noexcept {
            ++levelSaves;
            return true;
        }));

    // 깨끗하면 할 것이 없다.
    const StringView folder[] = {"/game/savecontent"};
    CHECK(!saving.HasDirtyUnder(folder));
    CHECK(saving.SaveUnder(folder) && levelSaves == 0);

    // 폴더 아래 둘만 저장한다(앞부분만 같은 SaveContentOther는 남는다).
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    REQUIRE(set.MarkDirty(FixedId(SecondSaveContentId)));
    REQUIRE(set.MarkDirty(FixedId(PrefixSaveContentId)));
    CHECK(saving.HasDirtyUnder(folder));
    REQUIRE(saving.SaveUnder(folder));
    CHECK(!set.Find(FixedId(FirstSaveContentId))->dirty &&
          !set.Find(FixedId(SecondSaveContentId))->dirty &&
          set.Find(FixedId(PrefixSaveContentId))->dirty && levelSaves == 0);
    CHECK(!saving.HasDirtyUnder(folder));
    const StringView other[] = {"/Game/SaveContentOther"};
    CHECK(saving.HasDirtyUnder(other));
    // 패키지 경로가 폴더 자신과 같으면 그 아래가 아니다.
    const StringView self[] = {PrefixSaveContentPath};
    CHECK(!saving.HasDirtyUnder(self));

    // 고른 에셋만 저장한다. 바뀌지 않은 것은 건너뛰고, 에셋 편집이 없으면 할 것이 없다.
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    const AssetId chosen[] = {FixedId(SecondSaveContentId), FixedId(FirstSaveContentId)};
    CHECK(saving.SaveAssets(chosen) && !set.Find(chosen[1])->dirty);
    CHECK(set.Find(FixedId(PrefixSaveContentId))->dirty && levelSaves == 0);
    CHECK(saving.SaveAssets(chosen) && saving.SaveAssets({}));

    // dirty 레벨: 그 아래면 콜백, 밖이면 부르지 않는다. 에셋 편집이 없어도 레벨은 본다.
    AssetOperationReport report(env.allocator);
    REQUIRE(scene.session.CreateLevel(LevelSaveContentPath, report));
    REQUIRE(levels.Open(report.id));
    REQUIRE(set.MarkDirty(report.id) && levels.IsDirty());
    bool levelSaveResult = true;
    ShellFolderSaving levelOnly(env.allocator, nullptr, levels,
                                ShellFolderSaving::SaveLevelCallback::CreateLambda(
                                    [&levelSaves, &levelSaveResult]() noexcept {
                                        ++levelSaves;
                                        return levelSaveResult;
                                    }));
    const StringView maps[] = {"/Game/Maps"};
    CHECK(levelOnly.HasDirtyUnder(maps) && !levelOnly.HasDirtyUnder(other));
    CHECK(levelOnly.SaveAssets(chosen));
    CHECK(levelOnly.SaveUnder(maps) && levelSaves == 1);
    CHECK(levelOnly.SaveUnder(other) && levelSaves == 1);

    // 레벨 저장 실패는 거짓이다(에셋 저장 실패는 ShellSaveContent 시험이 본다 — SaveUnder는 그
    // 결과를 그대로 돌려준다).
    levelSaveResult = false;
    CHECK(!levelOnly.SaveUnder(maps) && levelSaves == 2);

    // 레벨 저장 콜백이 없으면 dirty 레벨은 저장하지 못한다(Error와 거짓).
    ShellFolderSaving unbound(env.allocator, nullptr, levels,
                              ShellFolderSaving::SaveLevelCallback());
    CHECK(!unbound.SaveUnder(maps));

    // 저장 물음 사슬이 없으면 다음 할 일을 부르지 않는다(Error).
    bool continued = false;
    unbound.ConfirmSaveDirty(ShellFolderSaving::Continuation::CreateLambda(
        [&continued]() noexcept { continued = true; }));
    CHECK(!continued);

    // 에셋과 레벨이 함께면 에셋을 먼저 저장한다(레벨 콜백 때 에셋은 이미 깨끗하다).
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)));
    bool assetsSavedFirst = false;
    ShellFolderSaving both(
        env.allocator, &content, levels,
        ShellFolderSaving::SaveLevelCallback::CreateLambda([&set, &assetsSavedFirst]() noexcept {
            assetsSavedFirst = !set.Find(FixedId(FirstSaveContentId))->dirty;
            return true;
        }));
    const StringView game[] = {"/Game"};
    CHECK(both.SaveUnder(game) && assetsSavedFirst);

    // Save All은 마운트와 관계없이 모두 저장한다.
    REQUIRE(set.MarkDirty(FixedId(FirstSaveContentId)) &&
            set.MarkDirty(FixedId(PrefixSaveContentId)));
    assetsSavedFirst = false;
    CHECK(both.SaveAll() && assetsSavedFirst);
    CHECK(!set.Find(FixedId(PrefixSaveContentId))->dirty);

    // 읽기 전용 레벨은 대상이 아니다(켜지지 않고, 저장하면 콜백 없이 참 — Warning).
    REQUIRE(set.MarkReadOnly(report.id));
    REQUIRE(levels.IsDirty() && levels.IsReadOnly());
    const usize beforeReadOnly = levelSaves;
    levelSaveResult = true;
    CHECK(!levelOnly.HasDirtyUnder(maps));
    CHECK(levelOnly.SaveUnder(maps) && levelSaves == beforeReadOnly);
}

} // namespace shell_save_content_tests_file

#endif
