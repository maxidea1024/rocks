#pragma once

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../../EditorFramework/Tests/ShellNotificationTestSupport.h"

#include <Base/Compiler.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <EditorFramework/SourceCode/SourceCodeAccess.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Gameplay/LocalPlayer.h>
#include <Object/ObjectRegistry.h>
#include <Projects/EngineDirectory.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>
#include <UiCore/ManualClock.h>
#include <UiCore/ModalWindowService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>

// 레벨 스크립트 열기 시험이 함께 쓰는 장면이다(Docs/Design/LevelScript 11.10절 LS4c): 디스크의
// 프로젝트와 레벨, 알림 목록, 가짜 저장 컴파일과 가짜 편집기 실행기, 대화상자를 받는 창.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_script_test {

using namespace rocks::editor_level_session_test;
using namespace rocks::shell_notification_test;
using editor::LevelEditorMenuContext;
using editor::SparksCompileState;
using editor::SparksProgramChange;

inline constexpr ContextId LevelScriptConfigContext{0x4c534f50ull, 1};
inline constexpr Vec2 LevelScriptWindowSize{800.0f, 600.0f};
inline constexpr StringView LevelScriptEditorPath = "C:/Tools/Code/Code.exe";

// 프로젝트 폴더의 패키지를 그대로 답하는 가짜다. 시험이 상태를 바꾸고 변화를 알린다.
class FakeSparksProject final : public editor::SparksProject {
public:
    explicit FakeSparksProject(Allocator& allocator) noexcept
        : packages(allocator), schemas(allocator), changed(allocator) {
    }

    StringView Name() const noexcept override {
        return "cave-game";
    }

    bool IsCompileEnabled() const noexcept override {
        return enabled;
    }

    Text CompileOffReason() const noexcept override {
        return enabled ? Text() : Text::FromValue("Sparks compiles are off");
    }

    SparksCompileState CompileState() const noexcept override {
        return enabled ? state : SparksCompileState::Off;
    }

    Result<bool> FindPackageFolders(platform::FileSystem&, Array<String>& out,
                                    String& problem) const noexcept override {
        ++packageSearches;
        return Answer(packages, out, problem);
    }

    Result<bool> FindSchemaFolders(platform::FileSystem&, Array<String>& out,
                                   String& problem) const noexcept override {
        return Answer(schemas, out, problem);
    }

    MulticastDelegate<void(SparksProgramChange)>& OnProgramChanged() noexcept override {
        return changed;
    }

    bool enabled = true;
    SparksCompileState state = SparksCompileState::Ready;
    // 비어 있지 않으면 폴더를 찾지 못한 까닭이다.
    StringView reason{};
    Array<String> packages;
    Array<String> schemas;
    MulticastDelegate<void(SparksProgramChange)> changed;
    mutable uint32 packageSearches = 0;

private:
    Result<bool> Answer(const Array<String>& from, Array<String>& out,
                        String& problem) const noexcept {
        out.Clear();
        if (!reason.IsEmpty()) {
            auto told = problem.TryAssign(reason);
            return told ? Result<bool>::Success(false) : Result<bool>::Failure(told.Error());
        }

        for (const String& folder : from) {
            String copy(out.GetAllocator());
            auto kept = copy.TryAssign(folder.View());
            if (kept) {
                kept = out.TryPushBack(Move(copy));
            }

            if (!kept) {
                return Result<bool>::Failure(kept.Error());
            }
        }

        return Result<bool>::Success(true);
    }
};

// 편집기로 넘긴 마지막 위치를 적는다.
class RecordingLauncher final : public source_code::SourceCodeLauncher {
public:
    explicit RecordingLauncher(Allocator& allocator) noexcept : location(allocator) {
    }

    Result<void> CheckSourceFile(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> FindVisualStudioCode(String& executable) noexcept override {
        return executable.TryAssign(LevelScriptEditorPath);
    }

    Result<void> FindVisualStudio(String&) noexcept override {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<source_code::VisualStudioOpen> OpenInRunningVisualStudio(StringView, uint32,
                                                                    uint32) noexcept override {
        return Result<source_code::VisualStudioOpen>::Failure(ErrorCode::Unsupported);
    }

    Result<source_code::SourceLaunch> Launch(StringView,
                                             Span<const StringView> arguments) noexcept override {
        if (fails) {
            return Result<source_code::SourceLaunch>::Failure(ErrorCode::NotFound);
        }

        ++launches;
        CHECK(!arguments.IsEmpty());
        CHECK(location.TryAssign(arguments[arguments.Size() - 1]));
        return Result<source_code::SourceLaunch>::Success({});
    }

    Result<void> OpenWithDefaultApp(StringView path) noexcept override {
        if (fails) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        ++defaultOpens;
        return location.TryAssign(path);
    }

    // 연 파일이 이 글로 끝나는지다(줄과 열 앞까지).
    bool Opened(StringView fileEnd) const noexcept {
        return location.View().Contains(fileEnd, StringComparison::CaseSensitive);
    }

    String location;
    uint32 launches = 0;
    uint32 defaultOpens = 0;
    // 참이면 편집기를 열지 못한다.
    bool fails = false;
};

// 대화상자의 내용을 다른 Application에 붙인다.
class DialogWindow final : public ui::ModalWindowService {
public:
    explicit DialogWindow(ui::Application& app) noexcept : app_(app) {
    }

    Result<ui::ModalWindowId> OpenModal(ui::ModalWindowRequest&&,
                                        const SharedPtr<ui::Element>& content) noexcept override {
        app_.SetRoot(content);
        open_ = ++opens;
        return Result<ui::ModalWindowId>::Success(open_);
    }

    Result<void> CloseModal(ui::ModalWindowId id) noexcept override {
        if (id == 0 || id != open_) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        open_ = 0;
        return Result<void>::Success();
    }

    bool IsOpen() const noexcept {
        return open_ != 0;
    }

    uint32 opens = 0;

private:
    ui::Application& app_;
    ui::ModalWindowId open_ = 0;
};

struct FakeTryoutState final : editor::ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return inProgress;
    }

    bool inProgress = false;
};

// 장면의 레벨이 쓰는 게임플레이 타입과 시험용 타입을 등록한다. 하나라도 실패하면 거짓이다.
bool RegisterLevelScriptSceneTypes(ModuleRegistration& modules) noexcept;

// 값을 끝까지 읽지 못하는 객체를 outer 아래에 만든다(값의 깊이가 경로의 상한을 넘는다). 실패하면 빈
// 참조다.
RootRef<Object> MakeUnreadableObject(TypeRegistry& types, World& world,
                                     ObjectHandle outer) noexcept;

// 셰이퍼와 대화상자를 받는 창이다.
struct LevelScriptWindow {
    explicit LevelScriptWindow(Allocator& allocator) noexcept
        : app(allocator), dialogApp(allocator) {
        auto madeShaper = SharedPtr<NotificationTestShaper>::TryMake(allocator, allocator);
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto madeModals = SharedPtr<DialogWindow>::TryMake(allocator, dialogApp);
        REQUIRE(madeShaper && madeRoot && madeModals);
        shaper = SharedPtr<ui::TextShaper>(madeShaper.Value());
        root = madeRoot.Value();
        modals = madeModals.Value();
        REQUIRE(app.SetModalWindowService(SharedPtr<ui::ModalWindowService>(modals)));
        REQUIRE(dialogApp.SetModalWindowService(SharedPtr<ui::ModalWindowService>(modals)));
        app.SetClock(clock.Function());
        app.SetRoot(root);
    }

    ~LevelScriptWindow() noexcept {
        dialogApp.SetRoot({});
        app.SetRoot({});
    }

    ui::ManualClock clock;
    ui::Application app;
    ui::Application dialogApp;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<DialogWindow> modals;
};

struct LevelScriptBench {
    explicit LevelScriptBench(AssetEnv& env) noexcept
        : allocator(env.allocator), window(env.allocator), scene(env),
          objects(env.allocator, env.types, LevelScriptConfigContext, RegistryOptionsOf(env.names)),
          sparks(env.allocator), launcher(env.allocator),
          sourceCode(env.allocator, launcher, nullptr, notifications) {
        scene.extraTypes = &RegisterLevelScriptSceneTypes;
        REQUIRE(scene.Start(env));
        auto madeList = SharedPtr<ui::NotificationList>::TryMake(allocator, allocator,
                                                                 window.shaper, ui::Platform{});
        REQUIRE(madeList);
        list = madeList.Value();
        REQUIRE(window.root->TryAddSlot(list, 0));
        window.app.SetNotificationList(list);
        window.app.BeginFrame();
        REQUIRE(window.app.UpdatePaintCache(ui::Geometry::Root(LevelScriptWindowSize, {}), 1));
        notifications.Attach(list, {});

        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        settings = Move(made.Value());
        REQUIRE(settings->Initialize());
        REQUIRE(settings->RegisterSettings<GameplayClassesSettings>());
        REQUIRE(settings->Sync());
        AddEngineSchema();

        context = {.levels = scene.levels.Get(),
                   .types = &env.types,
                   .settings = settings.Get(),
                   .tryout = &tryout,
                   .assets = &scene.base.session,
                   .sparks = &sparks,
                   .sourceCode = &sourceCode,
                   .notifications = &notifications,
                   .window = window.root.Get(),
                   .shaper = window.shaper};
        REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    }

    ~LevelScriptBench() noexcept {
        context = {};
        notifications.Detach();
        settings.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    static RegistryOptions RegistryOptionsOf(NamePool& names) noexcept {
        RegistryOptions options;
        options.names = &names;
        return options;
    }

    void AddEngineSchema() noexcept {
        char engine[1024];
        auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
        REQUIRE(found);
        String schema(allocator);
        REQUIRE(schema.TryAssign(StringView(engine, found.Value())));
        REQUIRE(schema.TryAppend("/Source/Developer/SparksTestHost/Schema"));
        REQUIRE(sparks.schemas.TryPushBack(Move(schema)));
    }

    String PathOf(StringView relative) noexcept {
        String path(allocator);
        CHECK(path.TryAssign(scene.base.session.Layout().Root()));
        CHECK(path.TryAppend("/"));
        CHECK(path.TryAppend(relative));
        return path;
    }

    // 프로젝트 아래 folder에 패키지를 만들고 저장 컴파일이 찾게 한다.
    void AddPackage(StringView folder, StringView manifest) noexcept {
        REQUIRE(
            scene.base.MakeDirectory(scene.base.session.Layout().Root(), Slashed(folder).View()));
        String file(allocator);
        REQUIRE(file.TryAssign(folder) && file.TryAppend("/SparksPackage.json5"));
        REQUIRE(scene.base.WriteText(scene.base.session.Layout().Root(), file.View(), manifest));
        REQUIRE(sparks.packages.TryPushBack(PathOf(folder)));
    }

    String Slashed(StringView relative) noexcept {
        String path(allocator);
        CHECK(path.TryAssign("/") && path.TryAppend(relative));
        return path;
    }

    bool Exists(StringView relative) noexcept {
        return FileExists(PathOf(relative).View());
    }

    World& Edited() noexcept {
        return *scene.levels->GetWorld();
    }

    ObjectHandle Script() noexcept {
        return Edited().GetLevelScript(scene.levels->Level());
    }

    usize Records() noexcept {
        return scene.levels->Document()->History().UndoCount();
    }

    Allocator& allocator;
    LevelScriptWindow window;
    SharedPtr<ui::NotificationList> list;
    editor::EditorNotifications notifications;
    LevelScene scene;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> settings;
    FakeSparksProject sparks;
    RecordingLauncher launcher;
    editor::SourceCodeAccess sourceCode;
    FakeTryoutState tryout;
    LevelEditorMenuContext context;
};

} // namespace rocks::level_script_test

#endif // ROCKS_WITH_EDITOR_DATA
