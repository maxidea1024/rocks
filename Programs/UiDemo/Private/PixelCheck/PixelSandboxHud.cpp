#include "PixelSandboxHud.h"

#include "../DemoFiles.h"

#include <AssetDatabase/AssetTypeSession.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/CookedPackageIo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <Platform/AsyncFile.h>
#include <Platform/File.h>
#include <Task/WorkerScheduler.h>
#include <UiScreens/ScreenContainerWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogPixelSandboxHud{"UiDemo.PixelCheck"};
// HUD 타입 폐포 모듈이다(동작 표시줄·화면 스택 Widget이 UiWorld·UiScreens에 있다).
constexpr StringView SandboxHudTypeModule = "UiWorld";
// 도구라 로더 worker·IO worker 수를 고정한다(asset-load-cooked와 같다).
constexpr uint32 SandboxHudLoaderWorkers = 1;
constexpr uint32 SandboxHudIoWorkers = 1;
// 동기 대기 위치 이름이다(로더 진단).
constexpr const char SandboxHudLoadSite[] = "UiDemo SandboxHud pixel scene";
// 에셋 Registry와 장면 Registry의 문맥 id다("UIPXHUD").
constexpr ContextId SandboxHudAssetContext{0x5549505848554400ull, 1};
constexpr ContextId SandboxHudSceneContext{0x5549505848554400ull, 2};
// HUD 화면 스택 Widget 이름(UiSampleContent SandboxHudScreensName과 같다)과 묶을 UI 사용자다.
constexpr StringView SandboxHudScreensName = "Screens";
constexpr uint32 SandboxHudSceneUser = 0;

// hud 트리의 화면 스택을 장면 사용자에 묶는다. 오류: Resolve·FindWidget·BindPlayer의 오류.
Result<void> BindSandboxHudScreens(ObjectRegistry& objects, ObjectHandle hud) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectHandle screens;
    {
        auto widget = objects.Resolve<UserWidget>(access, hud);
        if (!widget) {
            return Result<void>::Failure(widget.Error());
        }

        auto tree = objects.Resolve<WidgetTree>(access, widget.Value().Get().Value()->Tree());
        if (!tree) {
            return Result<void>::Failure(tree.Error());
        }

        auto found = tree.Value().Get().Value()->FindWidget(objects, SandboxHudScreensName);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        screens = found.Value();
    }

    auto container = objects.ResolveForWrite<ScreenContainerWidget>(access, screens);
    return container ? container.Value().Get().Value()->BindPlayer(SandboxHudSceneUser)
                     : Result<void>::Failure(container.Error());
}

} // namespace

struct SandboxHudPixelSource::State {
    State(Allocator& allocator, ModuleLoader& modules) noexcept
        : types(allocator, modules, SandboxHudTypeModule), packageIo(allocator, io),
          scheduler(allocator), worker(scheduler, allocator), manifest(allocator) {
    }

    AssetTypeSession types;
    platform::AsyncIoContext io;
    bool ioStarted = false;
    AsyncCookedPackageIo packageIo;
    WorkerScheduler scheduler;
    bool schedulerStarted = false;
    WorkerSchedulerLoaderWorker worker;
    CookedManifest manifest;
    UniquePtr<AssetManager> manager;
    UniquePtr<ObjectRegistry> objects;
    RootRef<UserWidget> hud;
    SharedPtr<Element> root;
};

SandboxHudPixelSource::SandboxHudPixelSource(Allocator& allocator) noexcept
    : allocator_(allocator), root_(allocator) {
}

SandboxHudPixelSource::~SandboxHudPixelSource() noexcept {
    Release();
}

void SandboxHudPixelSource::Release() noexcept {
    if (!state_) {
        return;
    }

    State& state = *state_;
    // Widget이 Element를 먼저 놓은 뒤 쥔 루트를 놓는다(놓지 않은 채 떨어지면 UserWidget이 Warning).
    if (state.objects) {
        ObjectAccessScope scope(state.objects->OwnerAccess());
        if (!state.hud.Handle().IsNull()) {
            auto widget = state.objects->ResolveForWrite<UserWidget>(state.objects->OwnerAccess(),
                                                                     state.hud.Handle());
            if (widget) {
                widget.Value().Get().Value()->ReleaseElements();
            }
        }

        state.root = {};
        state.hud.Reset();
    }

    state.root = {};
    state.objects.Reset();
    if (state.manager) {
        (void)state.manager->Shutdown();
        state.manager.Reset();
    }

    if (state.schedulerStarted) {
        (void)state.scheduler.Shutdown();
    }

    if (state.ioStarted) {
        (void)state.io.Shutdown();
    }

    state_.Reset();
}

SharedPtr<Element> SandboxHudPixelSource::Root() const noexcept {
    return state_ ? state_->root : SharedPtr<Element>{};
}

Result<bool> SandboxHudPixelSource::Load(ModuleLoader& modules) noexcept {
    if (loadCalled_) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    loadCalled_ = true;
    const StringView profile = ResolveRuntimeProfile(StringView());
    if (auto found = RepositoryPath(SandboxHudCookDirectory, root_); !found) {
        Log::Error(LogPixelSandboxHud,
                   "The TestContent cook directory could not be found ({Error})",
                   ErrorCodeName(found.Error()));
        return Result<bool>::Failure(found.Error());
    }

    String manifestPath(allocator_);
    if (!root_.TryAppend("/") || !root_.TryAppend(profile) ||
        !manifestPath.TryAppend(root_.View()) || !manifestPath.TryAppend("/") ||
        !manifestPath.TryAppend(CookedManifestFileName)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> bytes(allocator_);
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), manifestPath.View(),
                                  CookedManifestMaxFileBytes, bytes, existed);
        !read) {
        Log::Error(LogPixelSandboxHud, "The cooked manifest {Path} could not be read ({Error})",
                   manifestPath.View(), ErrorCodeName(read.Error()));
        return Result<bool>::Failure(read.Error());
    }

    if (!existed) {
        return Result<bool>::Success(false);
    }

    auto made = UniquePtr<State>::TryMake(allocator_, allocator_, modules);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    state_ = Move(made.Value());
    State& state = *state_;
    // 실패하면 만든 것을 모두 놓는다(이 함수의 오류 경로 공통).
    const auto fail = [this](ErrorCode error) noexcept {
        Release();
        return Result<bool>::Failure(error);
    };

    AssetDiagnostic diagnostic;
    auto manifest = ReadCookedManifest(allocator_, bytes.View(), &diagnostic);
    if (!manifest) {
        Log::Error(LogPixelSandboxHud, "The cooked manifest {Path} is not valid ({Error})",
                   manifestPath.View(), ErrorCodeName(manifest.Error()));
        return fail(manifest.Error());
    }

    state.manifest = Move(manifest.Value());
    if (auto started = state.types.Start(); !started) {
        Log::Error(LogPixelSandboxHud, "The HUD type modules could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        return fail(started.Error());
    }

    // 로더 구성(EngineAssets 11.8절 4 순서): IO → 실행기 → AssetManager.
    if (auto started = state.io.Start(platform::DefaultAsyncIoBackend(), SandboxHudIoWorkers);
        !started) {
        Log::Error(LogPixelSandboxHud, "The HUD loader IO could not be started");
        return fail(ErrorCode::IoError);
    }

    state.ioStarted = true;
    WorkerSchedulerConfig schedulerConfig;
    schedulerConfig.workerCount = SandboxHudLoaderWorkers;
    if (auto started = state.scheduler.Start(schedulerConfig); !started) {
        Log::Error(LogPixelSandboxHud, "The HUD loader workers could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        return fail(started.Error());
    }

    state.schedulerStarted = true;
    AssetManagerConfig config;
    config.loader.allocator = &allocator_;
    config.loader.types = &state.types.Types();
    config.loader.manifest = &state.manifest;
    config.loader.cookedRoot = root_.View();
    config.loader.runtimeProfile = profile;
    config.loader.io = &state.packageIo;
    config.loader.worker = &state.worker;
    config.registryContext = SandboxHudAssetContext;
    config.registryOptions.names = &state.types.Names();
    auto manager = UniquePtr<AssetManager>::TryMake(allocator_, config);
    if (!manager) {
        return fail(manager.Error());
    }

    state.manager = Move(manager.Value());
    AssetManager& assets = *state.manager;
    if (auto initialized = assets.Initialize(&diagnostic); !initialized) {
        Log::Error(LogPixelSandboxHud, "The HUD asset manager could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return fail(initialized.Error());
    }

    auto id = assets.FindByPath(SandboxHudPixelAssetPath);
    if (!id) {
        Log::Error(LogPixelSandboxHud,
                   "The TestContent cook {Root} has no {Path} ({Error}); write it with "
                   "ui-sample-content and cook again",
                   root_.View(), SandboxHudPixelAssetPath, ErrorCodeName(id.Error()));
        return fail(id.Error());
    }

    AssetRequest request;
    request.id = id.Value();
    request.expectedType = GeneratedType<WidgetAsset>::Id();
    auto lease = assets.LoadBlocking(request, SandboxHudLoadSite, &diagnostic);
    if (!lease) {
        Log::Error(LogPixelSandboxHud, "The HUD {Path} could not be loaded ({Error})",
                   SandboxHudPixelAssetPath, ErrorCodeName(lease.Error()));
        return fail(lease.Error());
    }

    // 에셋 Registry 범위에서 Compile한다(Sandbox HUD와 같은 길 — template이 그래프 byte를 쥔다).
    Result<WidgetTemplate> compiled = Result<WidgetTemplate>::Failure(ErrorCode::NotFound);
    auto opened = assets.With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        auto asset = registry.Resolve<WidgetAsset>(registry.OwnerAccess(), object);
        compiled = asset ? asset.Value().Get().Value()->Compile(registry, allocator_)
                         : Result<WidgetTemplate>::Failure(asset.Error());
    });
    // template이 byte를 복사해 쥐므로 lease는 여기서 놓는다(실패 정리가 AssetManager를 닫기 전에).
    lease.Value() = AssetLease{};
    if (!opened || !compiled) {
        const ErrorCode error = !opened ? opened.Error() : compiled.Error();
        Log::Error(LogPixelSandboxHud, "The HUD {Path} could not be compiled ({Error})",
                   SandboxHudPixelAssetPath, ErrorCodeName(error));
        return fail(error);
    }

    RegistryOptions options;
    options.names = &state.types.Names();
    auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, state.types.Types(),
                                                      SandboxHudSceneContext, options);
    if (!objects) {
        return fail(objects.Error());
    }

    state.objects = Move(objects.Value());
    ObjectRegistry& scene = *state.objects;
    // 접근 범위와 빌림은 블록 안에서 끝낸다(실패 정리가 Registry를 부순다).
    ErrorCode failed = ErrorCode::None;
    {
        ObjectAccessScope scope(scene.OwnerAccess());
        auto instance = compiled.Value().Instantiate(scene);
        if (!instance) {
            Log::Error(LogPixelSandboxHud, "The HUD {Path} could not be instantiated ({Error})",
                       SandboxHudPixelAssetPath, ErrorCodeName(instance.Error()));
            failed = instance.Error();
        } else {
            state.hud = Move(instance.Value());
            // 화면 스택은 Element를 만들기 전에 UI 사용자에 묶는다(ScreenContainerWidget 계약 —
            // Sandbox는 PlayerScreenUi::AddScreens가 묶는다). 장면 Application의 사용자 0이다.
            const Result<void> bound = BindSandboxHudScreens(scene, state.hud.Handle());
            auto widget =
                bound ? scene.ResolveForWrite<UserWidget>(scene.OwnerAccess(), state.hud.Handle())
                      : Result<Borrow<UserWidget>>::Failure(bound.Error());
            auto element = widget ? widget.Value().Get().Value()->TakeElement(scene)
                                  : Result<SharedPtr<Element>>::Failure(widget.Error());
            if (element) {
                state.root = Move(element.Value());
            } else {
                Log::Error(LogPixelSandboxHud, "The HUD element could not be built ({Error})",
                           ErrorCodeName(element.Error()));
                failed = element.Error();
            }
        }
    }

    if (failed != ErrorCode::None) {
        return fail(failed);
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::ui
