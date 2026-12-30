#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellStartupLevel.h"

#include <Base/Compiler.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/Documents/EditorStartupSettings.generated.h>
#include <EditorBackend/Documents/LoadingSavingSettings.generated.h>
#include <EditorBackend/EditorBackend.module.generated.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 시작 레벨 시험이다(Docs/Design/RocksStrata/38-StartupLevel.ko.md 38.5절 SL1): 명령줄 >
// Last Opened의 lastLevel > editorStartupLevel 순서, None이면 명령줄만, 없는 경로·레벨 아닌 에셋·
// 잘못된 경로는 다음 단계로(실패한 lastLevel은 지워짐), 별칭으로 옮긴 레벨, 모두 없으면 열린 레벨
// 없음, 복구 대기·Resume·복구가 연 레벨이면 건너뜀, 연 레벨 경로를 lastLevel로 쓰고 이름 바꾸기를
// 따라감·사용자 파일로 저장, 파일이 없으면(사람 없는 실행) 쓰지 않음.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_startup_level_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;

namespace {

constexpr uint64 ArenaStartupLevelId = 3290;
constexpr uint64 HarborStartupLevelId = 3291;
constexpr uint64 PlainStartupAssetId = 3292;
constexpr StringView ArenaStartupLevelPath = "/Game/Maps/Arena";
constexpr StringView HarborStartupLevelPath = "/Game/Maps/Harbor";
constexpr StringView PlainStartupAssetPath = "/Game/Data/Plain";
constexpr StringView MissingStartupLevelPath = "/Game/Maps/Missing";
// 시험 설정 Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId StartupLevelConfigContext{0x5354415254555000, 1};
// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView StartupLevelProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 StartupLevelFileBytes = uint64{1} << 20;
// 시험 설정 입력 태그다.
constexpr StringView StartupLevelTestTag = "test";

RegistryOptions StartupConfigOptions(NamePool& pool) noexcept {
    RegistryOptions options;
    options.names = &pool;
    return options;
}

// 에셋 세션(레벨 둘과 레벨 아닌 에셋 하나)과 레벨 세션이다. 소멸: 레벨 세션 → 에셋 세션.
struct StartupScene {
    explicit StartupScene(AssetEnv& env) noexcept
        : allocator(env.allocator), base(env, "startup-level-project", "startup-level-engine") {
    }

    ~StartupScene() {
        levels.Reset();
    }

    bool Start(AssetEnv& env) noexcept {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !base.Prepare(env, nullptr) || !RegisterLevelAssetHooks(base.hooks) ||
            !base.Open(env) || !MakeLevel(env, ArenaStartupLevelPath, ArenaStartupLevelId) ||
            !MakeLevel(env, HarborStartupLevelPath, HarborStartupLevelId) ||
            !base.CreateSaved(PlainStartupAssetPath, PlainStartupAssetId) ||
            !base.session.Packages().Close(FixedId(PlainStartupAssetId))) {
            return false;
        }

        EditorLevelSessionConfig config;
        config.assets = &base.session;
        config.types = &env.types;
        auto made = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, config);
        if (!made) {
            return false;
        }

        levels = Move(made.Value());
        return true;
    }

    bool MakeLevel(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        auto scope = base.session.BeginWrite();
        return path && scope &&
               NewLevelAsset(allocator, base.session.Packages(), env.types, path.Value(),
                             FixedId(id)) &&
               base.session.Packages().Save(FixedId(id), scope.Value().Lock(),
                                            EditorSaveOptions{}) &&
               base.session.Packages().Close(FixedId(id));
    }

    // 레벨 세션 Open을 부르는 여는 함수다(셸 OpenLevelQuiet과 같은 계약 — 열린 다른 레벨은 Busy).
    ShellStartupLevel::OpenFunction Opener() noexcept {
        EditorLevelSession* session = levels.Get();
        return ShellStartupLevel::OpenFunction::CreateLambda(
            [session](AssetId id, AssetDiagnostic* failure) noexcept -> Result<void> {
                if (session->IsOpen()) {
                    return session->LevelId() == id ? Result<void>::Success()
                                                    : Result<void>::Failure(ErrorCode::Busy);
                }

                return session->Open(id, failure);
            });
    }

    bool IsOpenAt(uint64 id) const noexcept {
        return levels->IsOpen() && levels->LevelId() == FixedId(id);
    }

    Allocator& allocator;
    SessionScene base;
    UniquePtr<EditorLevelSession> levels;
};

// 시작 레벨 설정 셋을 등록한 config 문맥이다(withUser면 사용자 층 폴더가 있다 — 저장 확인). 소멸
// 순서: 문맥 → Registry → 등록 → pool → 형식.
struct StartupConfig {
    StartupConfig(Allocator& allocator, StringView root, StringView engineRoot,
                  bool withUser) noexcept
        : allocator(allocator), types(allocator), registration(types, allocator), names(allocator),
          objects(allocator, types, StartupLevelConfigContext, StartupConfigOptions(names)),
          user(allocator) {
        REQUIRE(names.Initialize());
        REQUIRE(generated::EditorBackend::RegisterModuleTypes(registration));
        REQUIRE(RegisterLevelAssetsTypes(registration));
        REQUIRE(user.TryAssign(root) && user.TryAppend("/User"));
        config::ConfigContextOptions options;
        if (withUser) {
            options.mode = config::ConfigMode::Standard;
            options.engineDir = engineRoot;
            options.projectDir = root;
            options.projectName = StartupLevelProjectName;
            options.userDataDir = user.View();
        }

        auto made =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
        REQUIRE(config->RegisterSettings<LoadingSavingSettings>());
        REQUIRE(config->RegisterSettings<EditorStartupSettings>());
        REQUIRE(config->RegisterSettings<MapsSettings>());
        REQUIRE(config->Sync());
    }

    ~StartupConfig() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(registration.Unregister());
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    // 시험 입력 하나로 Editor·Engine 값을 둔다(앞 입력은 바뀐다 — UserConfig 필드라 Editor 값은
    // 사용자 층이다).
    bool Set(StringView mode, StringView last, StringView projectDefault) noexcept {
        StringBuilder<> editor(allocator);
        StringBuilder<> engine(allocator);
        return editor.TryAppendFormat("{{\"LoadingSaving\":{{\"loadLevelAtStartup\":\"{}\"}},"
                                      "\"EditorStartup\":{{\"lastLevel\":\"{}\"}}}}",
                                      mode, last) &&
               engine.TryAppendFormat("{{\"Maps\":{{\"editorStartupLevel\":\"{}\"}}}}",
                                      projectDefault) &&
               config->ReplaceLayerText(config::ConfigLayer::User, StartupLevelTestTag, "Editor",
                                        "<test>", editor.View()) &&
               config->ReplaceLayerText(config::ConfigLayer::Project, StartupLevelTestTag, "Engine",
                                        "<test>", engine.View()) &&
               config->Sync();
    }

    // 저장한 사용자 Editor 파일을 읽어 이 문맥의 사용자 층에 넣는다(설정 왕복).
    bool LoadSavedUserFile() noexcept {
        StringBuilder<> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!path.TryAppendFormat("{}/{}/Config/Editor.json", user.View(),
                                  StartupLevelProjectName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), StartupLevelFileBytes,
                           bytes, existed) ||
            !existed) {
            return false;
        }

        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        return config::AddUserFileText(*config, config::UserChangeTag, "Editor", "<saved>", text) &&
               config->Sync();
    }

    StringView LastLevel() const noexcept {
        const void* value = config->FindSettings(GeneratedType<EditorStartupSettings>::Id());
        return value != nullptr ? static_cast<const EditorStartupSettings*>(value)->lastLevel.View()
                                : StringView();
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    ObjectRegistry objects;
    String user;
    UniquePtr<config::ConfigContext> config;
};

// 한 번의 시작이다(장면·config·셸 알림 없음 — 알림은 Warning으로 버려진다).
struct StartupRun {
    StartupRun(StartupScene& scene, StartupConfig& config, platform::FileSystem* files) noexcept
        : startup(scene.allocator, *scene.levels, scene.Opener(), scene.base.session, notifications,
                  config.config.Get(), files) {
    }

    EditorNotifications notifications;
    ShellStartupLevel startup;
};

} // namespace

// 순서: 명령줄 > Last Opened의 lastLevel > editorStartupLevel. None이면 명령줄만 본다.
TEST(ShellStartupLevel_Order) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StartupScene scene(env);
    REQUIRE(scene.Start(env));
    StartupConfig config(env.allocator, scene.base.project.Root(), scene.base.engine.Root(), false);

    // 명령줄이 설정보다 먼저다.
    REQUIRE(config.Set("LastOpened", ArenaStartupLevelPath, ArenaStartupLevelPath));
    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin(HarborStartupLevelPath, false);
        CHECK(scene.IsOpenAt(HarborStartupLevelId));
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::CommandLine);
    }

    REQUIRE(scene.levels->Close(true));
    // Last Opened면 lastLevel이 프로젝트 기본보다 먼저다.
    REQUIRE(config.Set("LastOpened", HarborStartupLevelPath, ArenaStartupLevelPath));
    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin({}, false);
        CHECK(scene.IsOpenAt(HarborStartupLevelId));
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::LastOpened);
    }

    REQUIRE(scene.levels->Close(true));
    // Project Default는 lastLevel을 보지 않는다.
    REQUIRE(config.Set("ProjectDefault", HarborStartupLevelPath, ArenaStartupLevelPath));
    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin({}, false);
        CHECK(scene.IsOpenAt(ArenaStartupLevelId));
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::ProjectDefault);
    }

    REQUIRE(scene.levels->Close(true));
    // None이면 설정 레벨을 열지 않지만 명령줄은 연다.
    REQUIRE(config.Set("None", HarborStartupLevelPath, ArenaStartupLevelPath));
    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin({}, false);
        CHECK(!scene.levels->IsOpen());
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::None);
    }

    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin(ArenaStartupLevelPath, false);
        CHECK(scene.IsOpenAt(ArenaStartupLevelId));
        // 두 번째 Begin은 무시다.
        REQUIRE(scene.levels->Close(true));
        run.startup.Begin(ArenaStartupLevelPath, false);
        CHECK(!scene.levels->IsOpen());
    }
}

// 실패한 단계는 건너뛴다: 없는 경로·레벨 아닌 에셋·경로 규칙 위반. 실패한 lastLevel은 지워진다.
// 모두 없으면 열린 레벨이 없다.
TEST(ShellStartupLevel_FailuresFallThrough) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StartupScene scene(env);
    REQUIRE(scene.Start(env));
    StartupConfig config(env.allocator, scene.base.project.Root(), scene.base.engine.Root(), false);

    REQUIRE(config.Set("LastOpened", MissingStartupLevelPath, ArenaStartupLevelPath));
    {
        // 레벨 아닌 에셋 명령줄 → 없는 lastLevel(지워짐 — 사용자 폴더가 없어 메모리 값) → 프로젝트
        // 기본.
        StartupRun run(scene, config, &platform::PhysicalFileSystem());
        run.startup.Begin(PlainStartupAssetPath, false);
        CHECK(scene.IsOpenAt(ArenaStartupLevelId));
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::ProjectDefault);
        CHECK(config.LastLevel().IsEmpty());
    }

    REQUIRE(scene.levels->Close(true));
    REQUIRE(config.Set("LastOpened", "not a path", "/Game/Bad Name?"));
    {
        StartupRun run(scene, config, &platform::PhysicalFileSystem());
        run.startup.Begin(MissingStartupLevelPath, false);
        CHECK(!scene.levels->IsOpen());
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::None);
        CHECK(config.LastLevel().IsEmpty());
    }

    // 설정 문맥이 없으면 명령줄만 본다.
    {
        EditorNotifications notifications;
        ShellStartupLevel startup(scene.allocator, *scene.levels, scene.Opener(),
                                  scene.base.session, notifications, nullptr, nullptr);
        startup.Begin({}, false);
        CHECK(!scene.levels->IsOpen());
    }
}

// 옮긴 레벨은 옛 경로의 별칭으로 찾는다.
TEST(ShellStartupLevel_FollowsAliases) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StartupScene scene(env);
    REQUIRE(scene.Start(env));
    StartupConfig config(env.allocator, scene.base.project.Root(), scene.base.engine.Root(), false);
    AssetOperationReport report(scene.allocator);
    REQUIRE(scene.base.session.Rename(HarborStartupLevelPath, "Port", report));

    StartupRun run(scene, config, nullptr);
    run.startup.Begin(HarborStartupLevelPath, false);
    CHECK(scene.IsOpenAt(HarborStartupLevelId));
    CHECK(run.startup.OpenedFrom() == StartupLevelSource::CommandLine);
}

// 복구 창이 기다리면 Resume까지 미룬다. 복구가 레벨을 열었으면 건너뛴다.
TEST(ShellStartupLevel_WaitsForRestore) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StartupScene scene(env);
    REQUIRE(scene.Start(env));
    StartupConfig config(env.allocator, scene.base.project.Root(), scene.base.engine.Root(), false);
    REQUIRE(config.Set("ProjectDefault", {}, ArenaStartupLevelPath));
    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin({}, true);
        CHECK(run.startup.IsWaiting() && !scene.levels->IsOpen());
        run.startup.Resume();
        CHECK(!run.startup.IsWaiting() && scene.IsOpenAt(ArenaStartupLevelId));
        // 기다리지 않을 때 Resume은 아무것도 하지 않는다.
        run.startup.Resume();
        CHECK(scene.IsOpenAt(ArenaStartupLevelId));
    }

    REQUIRE(scene.levels->Close(true));
    {
        StartupRun run(scene, config, nullptr);
        run.startup.Begin(HarborStartupLevelPath, true);
        // 복구가 다른 레벨을 열었다.
        REQUIRE(scene.levels->Open(FixedId(ArenaStartupLevelId)));
        run.startup.Resume();
        CHECK(scene.IsOpenAt(ArenaStartupLevelId));
        CHECK(run.startup.OpenedFrom() == StartupLevelSource::None);
    }
}

// 연 레벨의 경로를 lastLevel로 쓰고(사용자 파일 저장 — 새 문맥이 읽는다) 이름 바꾸기를 따라간다.
// 파일 시스템이 없으면(사람 없는 실행) 쓰지 않는다.
TEST(ShellStartupLevel_RemembersLastLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StartupScene scene(env);
    REQUIRE(scene.Start(env));
    {
        StartupConfig config(env.allocator, scene.base.project.Root(), scene.base.engine.Root(),
                             true);
        StartupRun run(scene, config, nullptr);
        REQUIRE(scene.levels->Open(FixedId(ArenaStartupLevelId)));
        run.startup.Tick();
        CHECK(config.LastLevel().IsEmpty() && run.startup.RememberedLevel().IsEmpty());
        REQUIRE(scene.levels->Close(true));
    }

    {
        StartupConfig config(env.allocator, scene.base.project.Root(), scene.base.engine.Root(),
                             true);
        StartupRun run(scene, config, &platform::PhysicalFileSystem());
        run.startup.Tick();
        CHECK(config.LastLevel().IsEmpty());
        REQUIRE(scene.levels->Open(FixedId(ArenaStartupLevelId)));
        run.startup.Tick();
        CHECK(config.LastLevel() == ArenaStartupLevelPath);
        CHECK(run.startup.RememberedLevel() == ArenaStartupLevelPath);

        // 열린 레벨 이름을 바꾸면 새 경로다.
        AssetOperationReport report(scene.allocator);
        REQUIRE(scene.base.session.Rename(ArenaStartupLevelPath, "Stadium", report));
        run.startup.Tick();
        CHECK(config.LastLevel() == "/Game/Maps/Stadium");

        // 다른 레벨을 열면 그 경로다.
        REQUIRE(scene.levels->Close(true));
        REQUIRE(scene.levels->Open(FixedId(HarborStartupLevelId)));
        run.startup.Tick();
        CHECK(config.LastLevel() == HarborStartupLevelPath);
        REQUIRE(scene.levels->Close(true));
    }

    // 저장한 값을 새 문맥이 읽는다.
    StartupConfig reread(env.allocator, scene.base.project.Root(), scene.base.engine.Root(), true);
    REQUIRE(reread.LoadSavedUserFile());
    CHECK(reread.LastLevel() == HarborStartupLevelPath);
}

TEST(ShellStartupLevel_SourceNames) {
    CHECK(StartupLevelSourceName(StartupLevelSource::None) == "none");
    CHECK(StartupLevelSourceName(StartupLevelSource::CommandLine) == "command line");
    CHECK(StartupLevelSourceName(StartupLevelSource::LastOpened) == "last opened level");
    CHECK(StartupLevelSourceName(StartupLevelSource::ProjectDefault) == "project default");
}

} // namespace shell_startup_level_tests_file

#endif
