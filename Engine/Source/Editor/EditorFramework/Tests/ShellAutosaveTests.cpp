#include "../../../Developer/AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../../Developer/AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../Private/Shell/AutosaveRestoreRow.h"
#include "../Private/Shell/ShellAutosave.h"

#include <Base/Compiler.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetTestFixtures/EditableAssets.generated.h>
#include <AssetTestFixtures/EditableAssets.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Time/TimeSpan.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 셸 자동 저장 시험이다(Docs/Design/RocksStrata/32-AutosaveShell.ko.md 32.5절): 시각을 넘기는
// Tick으로 경고 알림이 뜨고 남은 초가 줄고, Cancel이 미루고(Autosave postponed), Save Now가 다음
// Tick에 쓰고(Autosaved), 쓸 것이 없으면 Already auto-saved., 실패는 Fail 글이다. 바쁜 프레임은
// pending 글로 남는다. 설정 Sync가 서비스 설정을 바꾸고 꺼지면 떠 있는 경고를 미룸 글로 닫는다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_autosave_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::asset_database_test;
using namespace rocks::editor;
using namespace rocks::editor_set_test;
using asset_fixture::EditableAsset;

namespace {

constexpr uint64 FirstAutosaveAssetId = 3260;
constexpr uint64 SecondAutosaveAssetId = 3261;
constexpr uint64 BrokenAutosaveAssetId = 3262;
constexpr StringView FirstAutosaveAssetPath = "/Game/Auto/First";
constexpr StringView SecondAutosaveAssetPath = "/Game/Auto/Second";
// 사본 디렉터리를 새로 만들어야 하는 경로다(디렉터리 만들기 실패를 넣는다).
constexpr StringView BrokenAutosaveAssetPath = "/Game/Broken/Asset";
// 시험 시작 시각(Unix 초 — 2026-12-11T00:00:00Z)이다.
constexpr int64 ShellAutosaveStartUnixSeconds = 1796947200;
// 알림 글자 폭이다(셰이핑 결과는 보지 않는다).
constexpr float ShellAutosaveGlyphAdvance = 8.0f;
// 알림 목록 시험 창 크기다.
constexpr Vec2 ShellAutosaveArea{800, 600};
// 설정 시험 Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId ShellAutosaveConfigContext{0x4155544f53415645, 1};
// 설정 시험이 주는 주기(분)다(기본 10과 다르게).
constexpr uint32 ShellAutosaveSyncedMinutes = 3;

TimeSpan AutosaveTestSeconds(int64 seconds) noexcept {
    return TimeSpan::FromTicks(seconds * TimeSpan::TicksPerSecond);
}

class AutosaveTestShaper final : public ui::TextShaper {
public:
    explicit AutosaveTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float size) noexcept override {
        return ShapePlain(label, text.SourcePattern(), size);
    }

    // 묶인 레이블(굵은 알림 글자 포함)은 양식을 보지 않고 같은 폭으로 셰이핑한다.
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

            auto added = clusters.TryPushBack(
                {.byteEnd = offset.Value(), .advance = ShellAutosaveGlyphAdvance});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(source, clusters.View(), {}, size, false);
    }

    Allocator& allocator_;
};

// 알림 목록을 단 Application과 셸 알림 서비스다.
struct NoticeBench {
    explicit NoticeBench(Allocator& allocator) noexcept : app(allocator) {
        auto shaper = SharedPtr<AutosaveTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        REQUIRE(shaper && overlay);
        root = overlay.Value();
        auto made = SharedPtr<ui::NotificationList>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()), ui::Platform{});
        REQUIRE(made && root->TryAddSlot(made.Value(), 0));
        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(ShellAutosaveArea, {}), 1));
        notifications.Attach(list, {});
    }

    ~NoticeBench() noexcept {
        notifications.Detach();
    }

    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    EditorNotifications notifications;
};

// 자동 저장 장면이다: 디스크 임시 루트(잠금), 메모리 파일 시스템(Content·Saved), 저장하지 않은 새
// EditableAsset 패키지 하나(dirty — 사본 대상)를 연 집합.
struct AutosaveScene {
    explicit AutosaveScene(AssetEnv& env) noexcept
        : allocator(env.allocator), root("shell-autosave"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types) {
    }

    bool Start(AssetEnv& env) noexcept {
        if (!project.ready || !project.files.Ready() || !project.Rebuild() || !root.made) {
            return false;
        }

        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator,
                                                         SaveConfig(env, project, hooks));
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return false;
        }

        set = Move(made.Value());
        start = DateTime::TryFromUnixSeconds(ShellAutosaveStartUnixSeconds).Value();
        return Create(FirstAutosaveAssetPath, FirstAutosaveAssetId);
    }

    // 같은 프로젝트 파일 위에 새 집합을 연다(지난 세션이 끝난 뒤 — 연 패키지가 없다).
    bool ReopenSet(AssetEnv& env) noexcept {
        set.Reset();
        auto made = UniquePtr<EditorPackageSet>::TryMake(allocator, allocator,
                                                         SaveConfig(env, project, hooks));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        set = Move(made.Value());
        return true;
    }

    // 저장하지 않은 새 패키지를 만든다(dirty).
    bool Create(StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        return path && set->Create(path.Value(), GeneratedType<EditableAsset>::Id(), FixedId(id));
    }

    DateTime At(int64 seconds) const noexcept {
        return start + AutosaveTestSeconds(seconds);
    }

    Allocator& allocator;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    DateTime start{};
};

// LoadingSavingSettings를 등록한 config 문맥이다. 소멸 순서: 문맥 → Registry → 등록 → pool → 형식.
struct AutosaveConfig {
    explicit AutosaveConfig(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, ShellAutosaveConfigContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<LoadingSavingSettings>());
        REQUIRE(config->Sync());
    }

    ~AutosaveConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// item이 Pending(단추 둘)인 떠 있는 알림인지다.
bool IsPendingWarning(const SharedPtr<ui::NotificationItem>& item) noexcept {
    return item != nullptr &&
           item->GetCompletionState() == ui::NotificationCompletionState::Pending &&
           item->ButtonAt(0) != nullptr && item->ButtonAt(1) != nullptr;
}

// 마지막으로 닫은 알림이 state와 글 pattern인지다.
bool ClosedAs(const ShellAutosave& autosave, ui::NotificationCompletionState state,
              StringView pattern) noexcept {
    const SharedPtr<ui::NotificationItem> item = autosave.ClosedItem();
    return autosave.WarningItem() == nullptr && item != nullptr &&
           item->GetCompletionState() == state && autosave.ClosedText().SourcePattern() == pattern;
}

} // namespace

// 경고 알림: 마감 warningSeconds 안에서 뜨고 남은 초가 준다. Cancel은 마지막 Tick 시각 + 주기로
// 미루고 미룸 글로 닫는다. Save Now는 다음 Tick이 마감 전에 쓰고 Autosaved(Success)로 닫는다. 쓸
// 것이 없는 마감은 알리지 않는다. 바쁜 프레임은 pending 글로 남고, 그 사이 저장하면 Already
// auto-saved., 디렉터리 만들기 실패는 Fail 글이다.
TEST(ShellAutosave_WarningAndClose) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AutosaveScene scene(env);
    REQUIRE(scene.Start(env));
    NoticeBench bench(env.allocator);
    ShellAutosave autosave(env.allocator, *scene.set, scene.project.files, scene.project.layout,
                           bench.notifications, nullptr, nullptr);
    autosave.Tick(scene.At(0), false);
    CHECK(!autosave.IsStarted());
    REQUIRE(autosave.Start(scene.At(0)));
    CHECK(autosave.Start(scene.At(0)).Error() == ErrorCode::InvalidArgument);
    CHECK(!autosave.HasPendingRestore());

    const LoadingSavingSettings& settings = autosave.Service().Settings();
    const int64 interval = static_cast<int64>(settings.intervalMinutes) * AutosaveSecondsPerMinute;
    const int64 warning = static_cast<int64>(settings.warningSeconds);
    REQUIRE(warning > 2);
    CHECK(autosave.Service().NextDue() == scene.At(interval));

    // 경고 전에는 알림이 없다.
    autosave.Tick(scene.At(interval - warning - 1), false);
    CHECK(autosave.WarningItem() == nullptr && autosave.WarningSeconds() == -1);

    // 경고 안: 남은 초가 준다(같은 초는 그대로).
    autosave.Tick(scene.At(interval - warning), false);
    CHECK(IsPendingWarning(autosave.WarningItem()));
    CHECK(autosave.WarningSeconds() == warning);
    const SharedPtr<ui::NotificationItem> first = autosave.WarningItem();
    autosave.Tick(scene.At(interval - 1), false);
    CHECK(autosave.WarningItem() == first && autosave.WarningSeconds() == 1);

    // Cancel: 마지막 Tick 시각 + 주기로 미루고 닫는다(쓰지 않았다).
    autosave.Postpone();
    CHECK(ClosedAs(autosave, ui::NotificationCompletionState::None, "Autosave postponed"));
    CHECK(autosave.WarningSeconds() == -1);
    CHECK(autosave.Service().NextDue() == scene.At(2 * interval - 1));
    CHECK(autosave.Service().EntryCount() == 0);

    // Save Now: 마감 전 다음 Tick이 쓴다.
    const int64 secondDue = 2 * interval - 1;
    autosave.Tick(scene.At(secondDue - 2), false);
    CHECK(IsPendingWarning(autosave.WarningItem()) && autosave.WarningSeconds() == 2);
    autosave.SaveNow();
    autosave.Tick(scene.At(secondDue - 2), false);
    CHECK(ClosedAs(autosave, ui::NotificationCompletionState::Success, "Autosaved"));
    CHECK(autosave.Service().EntryCount() == 1);

    // 바뀌지 않은 패키지: 쓸 것이 없으므로 알리지 않고 다음 주기로 넘어간다.
    const int64 thirdDue = secondDue - 2 + interval;
    CHECK(autosave.Service().NextDue() == scene.At(thirdDue));
    autosave.Tick(scene.At(thirdDue - 1), false);
    CHECK(autosave.WarningItem() == nullptr);
    autosave.Tick(scene.At(thirdDue), false);
    CHECK(autosave.WarningItem() == nullptr);

    // 바쁜 프레임은 pending 글로 남는다. 그 사이 저장해 쓸 것이 없어지면 Already auto-saved.로
    // 닫는다.
    REQUIRE(scene.Create(SecondAutosaveAssetPath, SecondAutosaveAssetId));
    const int64 savedDue = thirdDue + interval;
    CHECK(autosave.Service().NextDue() == scene.At(savedDue));
    autosave.Tick(scene.At(savedDue), true);
    CHECK(IsPendingWarning(autosave.WarningItem()) && autosave.WarningSeconds() == 0);
    REQUIRE(scene.set->Save(FixedId(SecondAutosaveAssetId), scene.lock, EditorSaveOptions{}));
    autosave.Tick(scene.At(savedDue), false);
    CHECK(ClosedAs(autosave, ui::NotificationCompletionState::None, "Already auto-saved."));

    // 디렉터리 만들기 실패: Fail 글이다.
    REQUIRE(scene.Create(BrokenAutosaveAssetPath, BrokenAutosaveAssetId));
    scene.project.files.faults.makeDirectory = MemoryError;
    const int64 fourthDue = savedDue + interval;
    autosave.Tick(scene.At(fourthDue), false);
    CHECK(ClosedAs(autosave, ui::NotificationCompletionState::Fail,
                   "Auto-save failed. Please check the log for the details."));
    scene.project.files.faults.makeDirectory = {};

    // 정상 끝은 서비스를 멈춘다(두 번째는 아무것도 않는다).
    autosave.Shutdown();
    CHECK(!autosave.IsStarted());
    autosave.Shutdown();
    autosave.Tick(scene.At(fourthDue + interval), false);
    CHECK(autosave.WarningItem() == nullptr);
}

// 설정: 시작 때 config 값을 읽고, Sync가 LoadingSavingSettings를 바꾸면 다시 읽는다. 꺼지면 떠 있는
// 경고를 미룸 글로 닫는다. 소멸은 떠 있는 경고를 단추 없이 닫고 구독을 뗀다.
TEST(ShellAutosave_SettingsFollowConfig) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AutosaveScene scene(env);
    REQUIRE(scene.Start(env));
    NoticeBench bench(env.allocator);
    AutosaveConfig settings(env.allocator);
    SharedPtr<ui::NotificationItem> leftover;
    {
        ShellAutosave autosave(env.allocator, *scene.set, scene.project.files, scene.project.layout,
                               bench.notifications, settings.config.Get(), nullptr);
        REQUIRE(autosave.Start(scene.At(0)));
        CHECK(autosave.Service().Settings().intervalMinutes == AutosaveDefaultIntervalMinutes);

        REQUIRE(settings.config->AddLayerText(config::ConfigLayer::Session, "probe", "Editor",
                                              "<probe>",
                                              R"({"LoadingSaving": {"intervalMinutes": 3}})"));
        REQUIRE(settings.config->Sync());
        CHECK(autosave.Service().Settings().intervalMinutes == ShellAutosaveSyncedMinutes);

        // 경고를 띄운 뒤 끄면 다음 Tick이 미룸 글로 닫는다.
        const DateTime due = autosave.Service().NextDue();
        autosave.Tick(due - AutosaveTestSeconds(1), false);
        REQUIRE(IsPendingWarning(autosave.WarningItem()));
        REQUIRE(settings.config->AddLayerText(config::ConfigLayer::Session, "probe", "Editor",
                                              "<probe>",
                                              R"({"LoadingSaving": {"enabled": false}})"));
        REQUIRE(settings.config->Sync());
        CHECK(!autosave.Service().Settings().enabled);
        autosave.Tick(due, false);
        CHECK(ClosedAs(autosave, ui::NotificationCompletionState::None, "Autosave postponed"));

        // 다시 켜고 경고를 띄운 채 부순다.
        REQUIRE(settings.config->AddLayerText(config::ConfigLayer::Session, "probe", "Editor",
                                              "<probe>",
                                              R"({"LoadingSaving": {"enabled": true}})"));
        REQUIRE(settings.config->Sync());
        autosave.Tick(due, false);
        // 쓴 것을 다시 알리지 않으므로 새로 고친 것을 둔다.
        REQUIRE(scene.Create(SecondAutosaveAssetPath, SecondAutosaveAssetId));
        autosave.Tick(autosave.Service().NextDue() - AutosaveTestSeconds(1), false);
        leftover = autosave.WarningItem();
        REQUIRE(IsPendingWarning(leftover));
    }

    // 소멸 뒤: 알림은 단추를 숨기고(Pending 아님) 사라지고, Sync가 부서진 객체를 부르지 않는다.
    CHECK(leftover->GetCompletionState() == ui::NotificationCompletionState::None);
    CHECK(settings.config->Sync());
}

// 지난 세션: 새 패키지 둘의 사본을 쓰고 Shutdown 없이 끝난다(복구 켜짐 표). 다음 세션의
// ShellAutosave가 표를 읽어 복구 행을 내고, ApplyRestore가 고른 것을 dirty 패키지로 열고 나머지를
// 버린다. 사본이 사라진 항목은 실패로 보고되고 다음 실행이 다시 묻는다. DeferRestore는 아무것도
// 버리지 않고, SkipRestore는 모두 버린다.
TEST(ShellAutosave_RestoreChoices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    AutosaveScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.Create(SecondAutosaveAssetPath, SecondAutosaveAssetId));
    NoticeBench bench(env.allocator);
    auto session = [&](int64 seconds) noexcept {
        auto made = UniquePtr<ShellAutosave>::TryMake(env.allocator, env.allocator, *scene.set,
                                                      scene.project.files, scene.project.layout,
                                                      bench.notifications, nullptr, nullptr);
        CHECK(made);
        CHECK(made && made.Value()->Start(scene.At(seconds)));
        return made ? Move(made.Value()) : UniquePtr<ShellAutosave>();
    };

    // 지난 세션이 사본 둘을 쓰고 비정상으로 끝난다.
    {
        UniquePtr<ShellAutosave> crashed = session(0);
        REQUIRE(crashed != nullptr);
        CHECK(!crashed->HasPendingRestore());
        crashed->SaveNow();
        crashed->Tick(scene.At(1), false);
        CHECK(crashed->Service().EntryCount() == 2);
    }

    // 미루기: 버리지 않는다(다음 세션이 다시 묻는다).
    REQUIRE(scene.ReopenSet(env));
    {
        UniquePtr<ShellAutosave> deferred = session(2);
        REQUIRE(deferred != nullptr);
        REQUIRE(deferred->HasPendingRestore());
        Array<AutosaveRestoreRow> rows(env.allocator);
        REQUIRE(deferred->RestoreRows(rows));
        REQUIRE(rows.Size() == 2);
        CHECK(rows[0].asset == FixedId(FirstAutosaveAssetId) &&
              rows[0].path.View() == FirstAutosaveAssetPath && rows[0].newAsset);
        CHECK(rows[1].asset == FixedId(SecondAutosaveAssetId) && rows[1].newAsset);
        CHECK(rows[0].savedAt == scene.At(1));
        deferred->DeferRestore();
        CHECK(!deferred->HasPendingRestore());
    }

    // 고른 것(First)만 열고 Second는 버린다.
    REQUIRE(scene.ReopenSet(env));
    {
        UniquePtr<ShellAutosave> restored = session(3);
        REQUIRE(restored != nullptr);
        REQUIRE(restored->HasPendingRestore());
        const AssetId chosen[] = {FixedId(FirstAutosaveAssetId)};
        AutosaveRestoreReport report(env.allocator);
        REQUIRE(restored->ApplyRestore(chosen, report));
        CHECK(report.restored == 1 && report.failures.IsEmpty() && report.undiscarded == 0);
        CHECK(report.firstLevel.IsNull());
        CHECK(!restored->HasPendingRestore());
        const EditorPackageInfo* first = scene.set->Find(FixedId(FirstAutosaveAssetId));
        CHECK(first != nullptr && first->dirty);
        CHECK(scene.set->Find(FixedId(SecondAutosaveAssetId)) == nullptr);
        Array<AutosaveRestoreRow> rows(env.allocator);
        REQUIRE(restored->RestoreRows(rows));
        CHECK(rows.IsEmpty());
    }

    // 사본이 사라진 항목은 실패(다음 실행이 다시 묻는다), Skip은 남은 것을 모두 버린다.
    REQUIRE(scene.ReopenSet(env));
    REQUIRE(scene.Create(BrokenAutosaveAssetPath, BrokenAutosaveAssetId));
    String brokenCopy(env.allocator);
    {
        UniquePtr<ShellAutosave> writer = session(4);
        REQUIRE(writer != nullptr);
        writer->SaveNow();
        writer->Tick(scene.At(5), false);
        const AutosaveEntry* entry = writer->Service().FindEntry(FixedId(BrokenAutosaveAssetId));
        REQUIRE(entry != nullptr);
        REQUIRE(brokenCopy.TryAssign(scene.project.layout.SavedDirectory()) &&
                brokenCopy.TryAppend("/") && brokenCopy.TryAppend(entry->autosaveFile.View()));
    }

    REQUIRE(scene.ReopenSet(env));
    REQUIRE(scene.project.files.Delete(brokenCopy.View().Data(), brokenCopy.View().ByteCount()));
    {
        UniquePtr<ShellAutosave> failing = session(6);
        REQUIRE(failing != nullptr);
        REQUIRE(failing->HasPendingRestore());
        const AssetId chosen[] = {FixedId(BrokenAutosaveAssetId)};
        AutosaveRestoreReport report(env.allocator);
        REQUIRE(failing->ApplyRestore(chosen, report));
        REQUIRE(report.failures.Size() == 1);
        CHECK(report.failures[0].asset == FixedId(BrokenAutosaveAssetId) &&
              report.failures[0].path.View() == BrokenAutosaveAssetPath &&
              report.failures[0].error != ErrorCode::None);
        Array<AutosaveRestoreRow> rows(env.allocator);
        REQUIRE(failing->RestoreRows(rows));
        bool brokenLeft = false;
        for (const AutosaveRestoreRow& row : rows) {
            brokenLeft = brokenLeft || row.asset == FixedId(BrokenAutosaveAssetId);
        }

        CHECK(brokenLeft);
    }

    REQUIRE(scene.ReopenSet(env));
    {
        UniquePtr<ShellAutosave> skipping = session(7);
        REQUIRE(skipping != nullptr);
        REQUIRE(skipping->HasPendingRestore());
        auto skipped = skipping->SkipRestore();
        REQUIRE(skipped);
        CHECK(skipped.Value() == 0);
        Array<AutosaveRestoreRow> rows(env.allocator);
        REQUIRE(skipping->RestoreRows(rows));
        CHECK(rows.IsEmpty() && !skipping->HasPendingRestore());
    }
}

} // namespace shell_autosave_tests_file

#endif
