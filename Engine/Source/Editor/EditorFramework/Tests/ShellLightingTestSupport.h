#pragma once

#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellLightBake.h"
#include "../Private/Shell/ShellLightingPreferences.h"
#include "../Private/Shell/ShellLightingResults.h"

#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellHostProfile.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Material/MaterialModule.h>
#include <Platform/Thread.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressSnapshot.h>
#include <Projects/EngineDirectory.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLighting/StaticLightingModule.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 셸 조명 굽기 시험의 장면이다(Docs/Design/Ignis 14.16.7절): 디스크 임시 프로젝트, 등록부가 있는
// 편집 World, 알림 목록. 레벨은 구운 조명을 끄고 빈 자료에 이어 두어, 굽기가 worker 없이 바로
// 저장할 차례가 된다. 고친 것을 따라가지 않게 해서 Build가 바로 그 차례까지 간다. worker를 돌리는
// 굽기는 Ignis의 세션 시험과 RocksStrata self-test가 본다.
namespace rocks::shell_lighting_test {

using namespace rocks::editor;
using namespace rocks::editor_session_test;

inline constexpr uint64 LightingLevelId = 3810;
inline constexpr uint64 LightingDataId = 3811;
inline constexpr StringView LightingLevelPath = "/Game/Maps/Lit";
inline constexpr StringView LightingDataPath = "/Game/Maps/Lit_LightingData";
inline constexpr Vec2 NoticeArea{800.0f, 600.0f};
inline constexpr uint64 ProfileFileBytes = uint64{1} << 20;
inline constexpr StringView LightingCatalogOwner = "ShellLightingTests";

// 쿠킹 모듈의 리플렉션 타입을 등록한다.
Result<void> RegisterLightingCookTypes(ModuleRegistration& modules) noexcept;

struct LightingTryout final : ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return inProgress;
    }

    bool IsTryoutRunning() const noexcept override {
        return inProgress && !isWaiting;
    }

    bool inProgress = false;
    // 시작 요청만 걸려 기다린다.
    bool isWaiting = false;
};

// 편집 World에 조명 등록부와 렌더 장면(연결 없음)을 만드는 catalog다.
struct LightingCatalog {
    explicit LightingCatalog(Allocator& allocator) noexcept
        : types{LevelLightingRegistry::Type(), RenderSceneSubsystem::Type()}, catalog(allocator) {
        auto added = catalog.Add(LightingCatalogOwner, types);
        ready = added.IsOk();
        if (ready) {
            token = added.Value();
        }
    }

    ~LightingCatalog() {
        if (ready) {
            catalog.Remove(token);
        }
    }

    WorldSubsystemType types[2];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    bool ready = false;
};

// 알림 목록을 단 Application이다.
struct LightingNotices {
    LightingNotices(Allocator& allocator, EditorNotifications& service) noexcept
        : notifications(service), app(allocator) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return;
        }

        auto made = SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper.Value(),
                                                             ui::Platform{});
        root = overlay.Value();
        if (!made || !root->TryAddSlot(made.Value(), 0)) {
            return;
        }

        list = made.Value();
        app.SetClock(clock.Function());
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        ready = app.UpdatePaintCache(ui::Geometry::Root(NoticeArea, {}), 1).IsOk();
    }

    ~LightingNotices() {
        notifications.Detach();
    }

    usize Count() const noexcept {
        return list->Count();
    }

    StringView Last() const noexcept {
        return Count() != 0 ? list->Item(Count() - 1)->TextElement()->GetText() : StringView();
    }

    EditorNotifications& notifications;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::NotificationList> list;
    bool ready = false;
};

// 진행 중계를 켠다.
struct LightingProgressHub {
    explicit LightingProgressHub(Allocator& allocator) noexcept
        : snapshot(allocator), ready(ProgressHub::Get().Initialize(allocator, {}).IsOk()) {
    }

    ~LightingProgressHub() {
        if (ready) {
            ProgressHub::Get().Shutdown();
        }
    }

    // 상태 표시줄의 취소처럼 보이는 작업을 하나씩 취소한다. RequestCancelAllTopLevel은 뒤에
    // 시작하는 작업도 취소한다.
    bool CancelShownTasks() noexcept {
        if (!ProgressHub::Get().Snapshot(snapshot, cursor)) {
            return false;
        }

        bool cancelled = false;
        for (const ProgressTaskView& task : snapshot.tasks) {
            if (task.parent == NoProgressTask) {
                cancelled = ProgressHub::Get().RequestCancel(task.id).IsOk() || cancelled;
            }
        }

        return cancelled;
    }

    ProgressSnapshot snapshot;
    uint64 cursor = 0;
    bool ready;
};

// 예:
//   LightingScene scene("shell-light-bake");
//   REQUIRE(scene.ready);
//   scene.bake->Build();
//   REQUIRE(scene.Finish());
struct LightingScene {
    LightingScene(const char* projectTag, const char* engineTag, bool withProfile = true,
                  uint32 editDelayMilliseconds = DefaultLightBakeEditDelayMilliseconds) noexcept
        : base(env, projectTag, engineTag), catalog(env.allocator),
          notices(env.allocator, notifications), kinds(env.allocator, &env.types),
          preferences(nullptr, nullptr) {
        preferences.SetFollowsEdits(false);
        ready = env.Ready() && catalog.ready && notices.ready && RegisterTypes() &&
                base.Prepare(env, nullptr) && (!withProfile || CopyProfiles()) &&
                RegisterLevelAssetHooks(base.hooks) && base.Open(env) && MakeFiles() &&
                MakeSessions(editDelayMilliseconds);
    }

    ~LightingScene() {
        bake.Reset();
        results.Reset();
        levels.Reset();
    }

    bool RegisterTypes() noexcept {
        return RegisterWorldTypes(env.modules).IsOk() &&
               RegisterLevelAssetsTypes(env.modules).IsOk() &&
               RegisterStaticLightingTypes(env.modules).IsOk() &&
               RegisterWorldIntegrationTypes(env.modules).IsOk() &&
               RegisterTerrainTypes(env.modules).IsOk() &&
               RegisterMaterialTypes(env.modules).IsOk() &&
               RegisterLightingCookTypes(env.modules).IsOk();
    }

    // 저장소의 호스트 프로필을 임시 엔진 폴더에 둔다.
    bool CopyProfiles() noexcept {
        char engine[1024] = {};
        auto found = FindEngineDirectory(Span<char>(engine));
        if (!found || !base.MakeDirectory(base.engine.Root(), "/Config/TargetProfiles")) {
            return false;
        }

        const StringView names[] = {"Windows.json5", "Mac.json5"};
        for (const StringView name : names) {
            StringBuilder<1100> from(env.allocator);
            StringBuilder<256> to(env.allocator);
            Array<uint8> bytes(env.allocator);
            bool existed = false;
            if (!from.TryAppendFormat("{}/Config/TargetProfiles/{}",
                                      StringView(engine, found.Value()), name) ||
                !to.TryAppendFormat("{}/Config/TargetProfiles", base.engine.Root()) ||
                !ReadWholeFile(platform::PhysicalFileSystem(), from.View(), ProfileFileBytes, bytes,
                               existed) ||
                !existed ||
                !WriteFileAtomically(platform::PhysicalFileSystem(), env.allocator, to.View(), name,
                                     bytes.View())) {
                return false;
            }
        }

        return true;
    }

    // 빈 조명 자료와 그것을 가리키는 레벨이다.
    bool MakeFiles() noexcept {
        EditorPackageSet& packages = base.session.Packages();
        auto dataPath = ParseLogicalPath(env.allocator, LightingDataPath);
        auto levelPath = ParseLogicalPath(env.allocator, LightingLevelPath);
        auto scope = base.session.BeginWrite();
        if (!dataPath || !levelPath || !scope ||
            !packages.Create(dataPath.Value(), GeneratedType<LevelLightingData>::Id(),
                             FixedId(LightingDataId)) ||
            !packages.Save(FixedId(LightingDataId), scope.Value().Lock(), EditorSaveOptions{}) ||
            !packages.Close(FixedId(LightingDataId)) ||
            !NewLevelAsset(env.allocator, packages, env.types, levelPath.Value(),
                           FixedId(LightingLevelId)) ||
            !LinkLighting(packages)) {
            return false;
        }

        return packages.Save(FixedId(LightingLevelId), scope.Value().Lock(), EditorSaveOptions{}) &&
               packages.Close(FixedId(LightingLevelId));
    }

    static bool LinkLighting(EditorPackageSet& packages) noexcept {
        const EditorPackageInfo* info = packages.Find(FixedId(LightingLevelId));
        if (info == nullptr) {
            return false;
        }

        auto object = packages.Registry().FindChild(packages.Access(), info->package, "");
        if (!object) {
            return false;
        }

        auto borrowed =
            packages.Registry().ResolveForWrite<LevelAsset>(packages.Access(), object.Value());
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && value.Value()->lightingData.TryAssign(FixedId(LightingDataId), "");
    }

    bool MakeSessions(uint32 editDelayMilliseconds) noexcept {
        EditorLevelSessionConfig config;
        config.assets = &base.session;
        config.types = &env.types;
        config.subsystemCatalog = &catalog.catalog;
        auto madeLevels =
            UniquePtr<EditorLevelSession>::TryMake(env.allocator, env.allocator, config);
        if (!madeLevels) {
            return false;
        }

        levels = Move(madeLevels.Value());
        auto madeResults = UniquePtr<ShellLightingResults>::TryMake(env.allocator, env.allocator,
                                                                    *levels, base.session, kinds);
        if (!madeResults) {
            return false;
        }

        results = Move(madeResults.Value());
        ShellLightBakeDesc desc;
        auto madeProfile = UniquePtr<ShellHostProfile>::TryMake(
            env.allocator, env.allocator, test::ProcessModules(), env.types, base.session);
        if (!madeProfile) {
            return false;
        }

        hostProfile = Move(madeProfile.Value());
        desc.hostProfile = hostProfile.Get();
        desc.assets = &base.session;
        desc.levels = levels.Get();
        desc.tryout = &tryout;
        desc.preferences = &preferences;
        desc.results = results.Get();
        desc.notifications = &notifications;
        desc.lockRetryMilliseconds = 0;
        desc.editDelayMilliseconds = editDelayMilliseconds;
        auto madeBake = UniquePtr<ShellLightBake>::TryMake(env.allocator, env.allocator, desc);
        if (!madeBake) {
            return false;
        }

        bake = Move(madeBake.Value());
        return true;
    }

    // 레벨을 열고 구운 조명을 끈다.
    bool OpenDisabledLevel() noexcept {
        return levels->Open(FixedId(LightingLevelId)) &&
               EditSettings([](WorldSettings& settings) noexcept {
                   settings.forceNoPrecomputedLighting = true;
               });
    }

    // 연 레벨에 놓는 인자다. 레벨을 주지 않은 Actor는 저장하지 않는 persistent level에 놓여 굽기와
    // 관계없다.
    SpawnParams InLevel() const noexcept {
        return SpawnParams::At(Transform(), levels->GetWorld()->MainLevel());
    }

    template <class Fn>
    bool EditSettings(Fn&& fn) noexcept {
        World* world = levels->GetWorld();
        return world != nullptr && static_cast<bool>(world->WithWorldSettings<WorldSettings>(fn));
    }

    // 굽기가 끝날 때까지 프레임을 돌린다. 이 장면의 굽기는 스레드를 쓰지 않으므로 몇 프레임이면
    // 끝난다.
    bool Finish() noexcept {
        constexpr uint32 MaxFrames = 64;
        for (uint32 frame = 0; frame < MaxFrames && bake->IsBuilding(); ++frame) {
            bake->Tick();
        }

        return !bake->IsBuilding();
    }

    // 뒤 스레드가 장면을 읽는 굽기를 끝까지 돌린다.
    void FinishFollowing() noexcept {
        while (bake->IsBuilding()) {
            bake->Tick();
            platform::SleepFor(1);
        }
    }

    bool HasResult(StringView code) const noexcept {
        for (usize index = 0; index < results->Count(); ++index) {
            if (results->At(index).code == code) {
                return true;
            }
        }

        return false;
    }

    AssetEnv env;
    SessionScene base;
    LightingCatalog catalog;
    EditorNotifications notifications;
    LightingNotices notices;
    LightingTryout tryout;
    AssetKindRegistry kinds;
    ShellLightingPreferences preferences;
    UniquePtr<EditorLevelSession> levels;
    UniquePtr<ShellLightingResults> results;
    UniquePtr<ShellHostProfile> hostProfile;
    UniquePtr<ShellLightBake> bake;
    bool ready = false;
};

} // namespace rocks::shell_lighting_test
