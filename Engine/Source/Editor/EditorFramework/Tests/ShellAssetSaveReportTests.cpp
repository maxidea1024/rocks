#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellFolderSaving.h"
#include "../Private/Shell/ShellSaveContent.h"

#include <Base/Compiler.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/Documents/LoadingSavingSettings.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 함께 저장된 에셋 알림 시험이다(Docs/Design/MeshEditor 10.11절 4·5): 먼저 저장해야 하는 패키지가
// 함께 저장되면 그 id를 돌려주고 자동 저장 기록도 지운다, 고르지 않은 것만 알림 하나로 알린다, 고른
// 것은 두 번 저장하지 않는다, 폴더 밖의 것도 알린다, 실패하면 알림 없이 앞의 것은 저장된 채다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_save_report_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::EditorNotifications;
using editor::SaveContentFailure;
using editor::SaveContentRow;
using editor::ShellAssetEditing;
using editor::ShellFolderSaving;
using editor::ShellSaveContent;

namespace {

constexpr uint64 MeshId = 3401;
constexpr uint64 SkinId = 3402;
constexpr uint64 BonesId = 3403;
constexpr StringView MeshPath = "/Game/Report/Mesh";
constexpr StringView SkinPath = "/Game/Shared/Skin";
constexpr StringView BonesPath = "/Game/Shared/Bones";
constexpr float ReportGlyphAdvance = 8.0f;
constexpr Vec2 ReportArea{800, 600};
constexpr int64 ReportStartUnixSeconds = 1796947200;
constexpr uint32 ReportAutosaveMinutes = 1;

// 글자마다 같은 폭으로 셰이핑한다(글 내용만 본다).
class ReportTestShaper final : public ui::TextShaper {
public:
    explicit ReportTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle& style) noexcept override {
        return ShapePlain(label, resolved, style.size);
    }

private:
    Result<void> ShapePlain(ui::TextLabel& label, StringView source, float size) noexcept {
        auto count = source.TryCountCodePoints();
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        Array<text::TextCluster> clusters(allocator_);
        for (usize index = 1; index <= count.Value(); ++index) {
            auto offset = source.TryByteOffsetOfCodePoint(index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added =
                clusters.TryPushBack({.byteEnd = offset.Value(), .advance = ReportGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 저장해 둔 세 에셋을 연 셸 편집 세션과 알림 목록이다. Mesh는 Skin·Bones를 먼저 저장해야 한다.
struct ReportBench {
    ReportBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : allocator(env.allocator), app(env.allocator), scene(env, projectTag, engineTag) {
        auto shaper = SharedPtr<ReportTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay || !scene.Prepare(env, nullptr) || !scene.Open(env) ||
            !scene.CreateSaved(MeshPath, MeshId) || !scene.CreateSaved(SkinPath, SkinId) ||
            !scene.CreateSaved(BonesPath, BonesId)) {
            return;
        }

        root = overlay.Value();
        auto made = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
        if (!made || !root->TryAddSlot(made.Value(), 0)) {
            return;
        }

        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        EditorLevelSessionConfig levelConfig;
        levelConfig.assets = &scene.session;
        levelConfig.types = &env.types;
        auto madeLevels = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, levelConfig);
        if (!madeLevels || !app.UpdatePaintCache(ui::Geometry::Root(ReportArea, {}), 1)) {
            return;
        }

        levels = Move(madeLevels.Value());
        auto madeEditing =
            UniquePtr<ShellAssetEditing>::TryMake(allocator, allocator, scene.session, *levels);
        if (!madeEditing || !madeEditing.Value()->Start()) {
            return;
        }

        editing = Move(madeEditing.Value());
        editing->SetNotifications(&notifications);
        ready = true;
    }

    ~ReportBench() noexcept {
        notifications.Detach();
    }

    // Mesh가 first를 먼저 저장하라고 하고 셋을 모두 dirty로 둔다.
    bool Link(Span<const AssetId> first) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        EditorImportState state(allocator);
        return set.CopyImportState(FixedId(MeshId), state) && state.saveFirst.TryAppend(first) &&
               set.SetImportState(FixedId(MeshId), Move(state)) && set.MarkDirty(FixedId(MeshId)) &&
               set.MarkDirty(FixedId(SkinId)) && set.MarkDirty(FixedId(BonesId));
    }

    const EditorPackageInfo& Info(uint64 id) noexcept {
        return *scene.session.Packages().Find(FixedId(id));
    }

    // index번째 알림 글이다(없으면 빈 view).
    StringView Notice(usize index) noexcept {
        ui::NotificationItem* item = list->Item(index);
        return item != nullptr && item->TextElement() != nullptr ? item->TextElement()->GetText()
                                                                 : StringView();
    }

    Allocator& allocator;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
    SessionScene scene;
    UniquePtr<EditorLevelSession> levels;
    UniquePtr<ShellAssetEditing> editing;
    bool ready = false;
};

} // namespace

// 저장이 함께 저장한 id를 저장 순서로 돌려주고 자동 저장 기록도 모두 지운다. 알림은 부르는 쪽이
// 청할 때만 뜨고, 하나면 그 이름, 여럿이면 수다. 고른 것이 실패했으면 알림이 없다.
TEST(ShellAssetSave_ReportsAlsoSaved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReportBench bench(env, "shell-save-report-project", "shell-save-report-engine");
    REQUIRE(bench.ready);
    editor::LoadingSavingSettings settings;
    settings.intervalMinutes = ReportAutosaveMinutes;
    EditorPackageSet& set = bench.scene.session.Packages();
    editor::AutosaveService autosave(env.allocator, set, platform::PhysicalFileSystem(),
                                     bench.scene.session.Layout(), settings);
    const DateTime start = DateTime::TryFromUnixSeconds(ReportStartUnixSeconds).Value();
    REQUIRE(autosave.Start(start) && bench.editing->SetAutosave(&autosave));

    const AssetId both[] = {FixedId(SkinId), FixedId(BonesId)};
    REQUIRE(bench.Link(both));
    REQUIRE(autosave.Tick(
        start + TimeSpan::FromTicks(ReportAutosaveMinutes * editor::AutosaveSecondsPerMinute *
                                    TimeSpan::TicksPerSecond)));
    REQUIRE(autosave.EntryCount() == 3);
    Array<AssetId> also(env.allocator);
    REQUIRE(bench.editing->Save(FixedId(MeshId), nullptr, &also));
    REQUIRE(also.Size() == 2);
    CHECK(also[0] == both[0] && also[1] == both[1] && !bench.Info(SkinId).dirty &&
          !bench.Info(BonesId).dirty && !bench.Info(MeshId).dirty);
    CHECK(autosave.EntryCount() == 0 && bench.list->Count() == 0);

    bench.editing->ReportAlsoSaved(FixedId(MeshId), also.View(), true);
    CHECK(bench.list->Count() == 1 && bench.Notice(0) == "Saved Mesh and 2 other assets");
    bench.editing->ReportAlsoSaved(FixedId(MeshId), Span<const AssetId>(both, 1), true);
    CHECK(bench.list->Count() == 2 && bench.Notice(1) == "Saved Mesh and Skin");
    bench.editing->ReportAlsoSaved(FixedId(MeshId), also.View(), false);
    bench.editing->ReportAlsoSaved(FixedId(MeshId), {}, true);
    CHECK(bench.list->Count() == 2);
    REQUIRE(bench.editing->SetAutosave(nullptr));
}

// Save Content: 행이 먼저 저장할 것을 알고, 고른 것은 한 번만 저장하며, 고르지 않았는데 함께 저장된
// 것만 알린다. 폴더 Save All은 폴더 밖의 것을 알린다.
TEST(ShellAssetSave_SelectedAndFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ReportBench bench(env, "shell-save-chosen-project", "shell-save-chosen-engine");
    REQUIRE(bench.ready);
    ShellSaveContent content(env.allocator, *bench.editing, SharedPtr<ui::TextShaper>());
    const AssetId both[] = {FixedId(SkinId), FixedId(BonesId)};
    REQUIRE(bench.Link(both));
    Array<SaveContentRow> rows(env.allocator);
    REQUIRE(content.CollectRows(rows) && rows.Size() == 3);
    for (const SaveContentRow& row : rows) {
        CHECK(row.first.Size() == (row.id == FixedId(MeshId) ? 2u : 0u));
    }

    // 모두 골랐으면 저장은 하나씩이고 알림이 없다.
    const uint64 saves = bench.Info(SkinId).saves;
    const AssetId all[] = {FixedId(MeshId), FixedId(SkinId), FixedId(BonesId)};
    REQUIRE(content.SaveSelected(all, nullptr));
    CHECK(bench.Info(SkinId).saves == saves + 1 && bench.Info(BonesId).saves == saves + 1 &&
          bench.list->Count() == 0);

    // 고르지 않은 Bones만 알린다.
    REQUIRE(bench.Link(both));
    const AssetId two[] = {FixedId(MeshId), FixedId(SkinId)};
    REQUIRE(content.SaveSelected(two, nullptr));
    CHECK(!bench.Info(BonesId).dirty && bench.list->Count() == 1 &&
          bench.Notice(0) == "Saved Mesh and Bones");

    // 폴더 밖의 둘을 알린다.
    REQUIRE(bench.Link(both));
    ShellFolderSaving saving(env.allocator, &content, *bench.levels,
                             ShellFolderSaving::SaveLevelCallback());
    const StringView folder[] = {"/Game/Report"};
    REQUIRE(saving.SaveUnder(folder));
    CHECK(!bench.Info(SkinId).dirty && !bench.Info(MeshId).dirty && bench.list->Count() == 2 &&
          bench.Notice(1) == "Saved Mesh and 2 other assets");

    // 먼저 저장할 것 가운데 둘째가 실패하면(쓰기 보호) 알림이 없고 앞의 것은 저장된 채다.
    REQUIRE(bench.Link(both));
    REQUIRE(bench.scene.session.Packages().MarkWriteProtected(FixedId(BonesId)));
    SaveContentFailure failure;
    const AssetId mesh[] = {FixedId(MeshId)};
    CHECK(!content.SaveSelected(mesh, &failure));
    CHECK(failure.id == FixedId(MeshId) && failure.error == ErrorCode::PermissionDenied &&
          failure.diagnostic.asset == FixedId(BonesId));
    // 실패 문구는 고른 것이 아니라 실패한 것을 가리킨다.
    CHECK(bench.editing->FailedFirstPath(FixedId(MeshId), failure.diagnostic) == BonesPath &&
          bench.editing->FailedFirstPath(FixedId(BonesId), failure.diagnostic).IsEmpty() &&
          bench.editing->FailedFirstPath(FixedId(MeshId), {}).IsEmpty());
    CHECK(!bench.Info(SkinId).dirty && bench.Info(BonesId).dirty && bench.Info(MeshId).dirty &&
          bench.list->Count() == 2);
}

} // namespace shell_asset_save_report_tests_file

#endif
