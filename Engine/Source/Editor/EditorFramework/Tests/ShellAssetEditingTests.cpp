#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"

#include <Base/Compiler.h>
#include <Core/Time/DateTime.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 셸 에셋 편집 세션 시험이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md 33.10절 ST8d2a): 시작 전
// NotReady, 같은 id 두 번 열기는 같은 문서, 닫힌 패키지는 집합에서 열고 없는 id는 NotFound(패키지
// 그대로), dirty 목록, 저장(dirty 지움·자동 저장 항목 지움), 문서 닫기(패키지는 열린 채 dirty
// 그대로), 그래프 편집 기반 소유(MaterialEditor 5.6절).
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_editing_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetDocument;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::ShellAssetEditing;

namespace {

constexpr uint64 HeroShellEditId = 3270;
constexpr uint64 OtherShellEditId = 3271;
constexpr uint64 MissingShellEditId = 3279;
constexpr StringView HeroShellEditPath = "/Game/ShellEdit/Hero";
constexpr StringView OtherShellEditPath = "/Game/ShellEdit/Other";
// 자동 저장 주기(분)와 시작 시각(Unix 초 — 2026-12-12T00:00:00Z)이다.
constexpr uint32 ShellEditAutosaveMinutes = 1;
constexpr int64 ShellEditAutosaveStartUnixSeconds = 1797033600;

template <typename T>
ErrorCode ShellEditErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

bool HasShellEditId(const Array<AssetId>& ids, uint64 id) noexcept {
    for (const AssetId& at : ids) {
        if (at == FixedId(id)) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(ShellAssetEditing_OpenSaveClose) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-asset-editing-project", "shell-asset-editing-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved(HeroShellEditPath, HeroShellEditId));
    REQUIRE(scene.CreateSaved(OtherShellEditPath, OtherShellEditId));
    EditorPackageSet& set = scene.session.Packages();
    REQUIRE(set.Close(FixedId(OtherShellEditId)));

    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);

    editor::LoadingSavingSettings settings;
    settings.intervalMinutes = ShellEditAutosaveMinutes;
    editor::AutosaveService autosave(env.allocator, set, platform::PhysicalFileSystem(),
                                     scene.session.Layout(), settings);
    const DateTime start = DateTime::TryFromUnixSeconds(ShellEditAutosaveStartUnixSeconds).Value();
    const DateTime due =
        start + TimeSpan::FromTicks(ShellEditAutosaveMinutes * editor::AutosaveSecondsPerMinute *
                                    TimeSpan::TicksPerSecond);
    {
        ShellAssetEditing editing(env.allocator, scene.session, levels);
        CHECK(ShellEditErrorOf(editing.Open(FixedId(HeroShellEditId))) == ErrorCode::NotReady);
        CHECK(ShellEditErrorOf(editing.Save(FixedId(HeroShellEditId))) == ErrorCode::NotReady);
        REQUIRE(editing.Start());
        CHECK(editing.IsStarted() && &editing.Commands() == &levels.Commands());
        REQUIRE(autosave.Start(start));
        REQUIRE(editing.SetAutosave(&autosave));

        // 같은 id는 같은 문서다(레벨 세션의 문서 표에 하나).
        auto hero = editing.Open(FixedId(HeroShellEditId));
        REQUIRE(hero);
        auto again = editing.Open(FixedId(HeroShellEditId));
        REQUIRE(again);
        CHECK(again.Value() == hero.Value() && levels.Documents().Count() == 1);

        // 닫힌 패키지는 집합에서 연다. 없는 id는 NotFound이고 집합은 그대로다.
        CHECK(set.Find(FixedId(OtherShellEditId)) == nullptr);
        auto other = editing.Open(FixedId(OtherShellEditId));
        REQUIRE(other);
        CHECK(set.Find(FixedId(OtherShellEditId)) != nullptr);
        const usize openCount = set.Count();
        CHECK(ShellEditErrorOf(editing.Open(FixedId(MissingShellEditId))) == ErrorCode::NotFound);
        CHECK(set.Count() == openCount && levels.Documents().Count() == 2);

        // dirty 목록은 dirty 패키지만이다(열린 레벨 없음).
        Array<AssetId> dirty(env.allocator);
        REQUIRE(editing.DirtyPackages(dirty));
        CHECK(dirty.Size() == 0);
        REQUIRE(set.MarkDirty(FixedId(HeroShellEditId)));
        REQUIRE(editing.DirtyPackages(dirty));
        CHECK(dirty.Size() == 1 && HasShellEditId(dirty, HeroShellEditId));

        // 자동 저장이 dirty 사본을 쓰고, 저장이 dirty와 항목을 지운다.
        auto tick = autosave.Tick(due);
        REQUIRE(tick);
        CHECK(tick.Value().written == 1 && autosave.FindEntry(FixedId(HeroShellEditId)) != nullptr);
        REQUIRE(editing.Save(FixedId(HeroShellEditId)));
        CHECK(!set.Find(FixedId(HeroShellEditId))->dirty);
        CHECK(autosave.FindEntry(FixedId(HeroShellEditId)) == nullptr);
        dirty.Clear();
        REQUIRE(editing.DirtyPackages(dirty));
        CHECK(dirty.Size() == 0);

        // 문서 닫기는 패키지를 남긴다(dirty 그대로 — 나가기 물음이 묻는다).
        REQUIRE(set.MarkDirty(FixedId(OtherShellEditId)));
        REQUIRE(editing.CloseDocument(*other.Value()));
        CHECK(editing.Editing().FindDocument(FixedId(OtherShellEditId)) == nullptr);
        CHECK(levels.Documents().Count() == 1);
        const EditorPackageInfo* kept = set.Find(FixedId(OtherShellEditId));
        REQUIRE(kept != nullptr);
        CHECK(kept->dirty);
        REQUIRE(editing.DirtyPackages(dirty));
        CHECK(dirty.Size() == 1 && HasShellEditId(dirty, OtherShellEditId));

        // 저장할 수 없는 dirty 패키지(쓰기 보호 — `/Engine`)는 목록에서 뺀다(MaterialEditor 5.7절
        // ME1b4 세부 1 — 저장이 언제나 거부된다).
        REQUIRE(set.MarkWriteProtected(FixedId(OtherShellEditId)));
        dirty.Clear();
        REQUIRE(editing.DirtyPackages(dirty));
        CHECK(dirty.Size() == 0 && set.Find(FixedId(OtherShellEditId))->dirty);
    }

    // 소멸이 참여자를 뗀다(뒤 Tick이 부서진 기반을 부르지 않는다).
    auto after = autosave.Tick(
        due + TimeSpan::FromTicks(ShellEditAutosaveMinutes * editor::AutosaveSecondsPerMinute *
                                  TimeSpan::TicksPerSecond));
    REQUIRE(after);
    CHECK(after.Value().failed == 0);
    REQUIRE(autosave.Shutdown(true));
}

// 그래프 편집 기반 소유(MaterialEditor 5.6절): 시작 전 null, AssetEditing 시작이 실패하면(집합에
// 다른 닫기 guard — Busy) 둘 다 null, 시작하면 레벨 세션의 문서 표를 쓰는 둘이 생기고, 문서 닫기가
// 취소 경로를 지나며, 부순 뒤 집합의 닫기 guard가 풀린다(AssetEditing까지 부서짐).
TEST(ShellAssetEditing_GraphEditing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-asset-graphs-project", "shell-asset-graphs-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved(HeroShellEditPath, HeroShellEditId));
    EditorPackageSet& set = scene.session.Packages();

    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    {
        ShellAssetEditing editing(env.allocator, scene.session, levels);
        CHECK(editing.Graphs() == nullptr && editing.GraphCommandsOf() == nullptr);
        {
            editor::AssetEditing blocker(env.allocator, set, levels.Documents());
            REQUIRE(blocker.Start());
            CHECK(ShellEditErrorOf(editing.Start()) == ErrorCode::Busy);
            CHECK(!editing.IsStarted());
            CHECK(editing.Graphs() == nullptr && editing.GraphCommandsOf() == nullptr);
        }

        REQUIRE(editing.Start());
        REQUIRE(editing.Graphs() != nullptr && editing.GraphCommandsOf() != nullptr);
        CHECK(&editing.Graphs()->Documents() == &levels.Documents());
        CHECK(editing.Graphs()->SessionCount() == 0);
        CHECK(!editing.GraphCommandsOf()->InteractionOpen());

        // 닫기 경로: 열린 bracket이 없으면 취소 0개로 지나 문서를 닫는다.
        auto hero = editing.Open(FixedId(HeroShellEditId));
        REQUIRE(hero);
        REQUIRE(editing.CloseDocument(*hero.Value()));
        CHECK(editing.Editing().FindDocument(FixedId(HeroShellEditId)) == nullptr);

        // 문서를 연 채 부순다(GraphCommands → GraphEditing → AssetEditing).
        REQUIRE(editing.Open(FixedId(HeroShellEditId)));
    }

    CHECK(set.CloseGuard() == nullptr);
    editor::AssetEditing after(env.allocator, set, levels.Documents());
    CHECK(after.Start());
}

// 값을 끄는 도중 창이 닫힌다: 끌던 값은 시작 값으로 돌아가고 열린 Transaction과 끌기가 남지 않는다.
// 기록이 없으므로 패키지도 깨끗하고, 다른 문서를 바로 고칠 수 있다.
TEST(ShellAssetEditing_CloseCancelsDrags) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-asset-drags-project", "shell-asset-drags-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    REQUIRE(scene.CreateSaved(HeroShellEditPath, HeroShellEditId));
    EditorPackageSet& set = scene.session.Packages();
    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    ShellAssetEditing editing(env.allocator, scene.session, levels);
    REQUIRE(editing.Start());
    auto opened = editing.Open(FixedId(HeroShellEditId));
    REQUIRE(opened);
    AssetDocument& hero = *opened.Value();

    ObjectRegistry& registry = set.Registry();
    auto object = registry.FindChild(set.Access(), hero.Package(), "");
    REQUIRE(object);
    const auto level = [&]() noexcept {
        int32 value = -1;
        (void)WithBorrow<EditableAsset>(registry, object.Value(),
                                        [&](EditableAsset& asset) noexcept {
                                            value = asset.level;
                                            return true;
                                        });
        return value;
    };
    const int32 start = level();
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(registry, set.Access(), object.Value(), "level", path));
    editor::CommandHeader header;
    header.requestId = 1;
    header.document = hero.Id();
    header.expectedRevision = editor::AnyRevision;
    const ObjectHandle targets[] = {object.Value()};
    auto begun = editing.Commands().BeginInteractive(header, targets, path.View());
    REQUIRE(begun.IsSuccess());
    header.transactionId = begun.transactionId;
    FieldValue value(env.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = start + 9;
    REQUIRE(editing.Commands().UpdateInteractive(header, value).IsSuccess());
    CHECK(level() == start + 9 && hero.OpenDrags() == 1);

    editor::TransactionHistory& history = editing.Editing().History();
    REQUIRE(editing.CloseDocument(hero));
    CHECK(level() == start && !history.IsOpen() && history.UndoCount() == 0);
    CHECK(!set.Find(FixedId(HeroShellEditId))->dirty);
    CHECK(editing.Editing().FindDocument(FixedId(HeroShellEditId)) == nullptr &&
          editing.Editing().CheckIdle());
}

// 셸이 사는 동안 세션이 그 편집 기반으로 열린 채 재임포트한다(Docs/Design/Font 14.6절 4).
TEST(ShellAssetEditing_OffersReimportEditing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SessionScene scene(env, "shell-asset-reimport-project", "shell-asset-reimport-engine");
    REQUIRE(scene.Prepare(env, nullptr) && scene.Open(env));
    EditorLevelSessionConfig levelConfig;
    levelConfig.assets = &scene.session;
    levelConfig.types = &env.types;
    EditorLevelSession levels(env.allocator, levelConfig);
    {
        ShellAssetEditing editing(env.allocator, scene.session, levels);
        CHECK(scene.session.ReimportEditing() == nullptr);
        REQUIRE(editing.Start());
        CHECK(scene.session.ReimportEditing() != nullptr);
    }

    CHECK(scene.session.ReimportEditing() == nullptr);
}

} // namespace shell_asset_editing_tests_file

#endif
