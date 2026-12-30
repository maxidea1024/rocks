#include "PixelSandboxScenes.h"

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
#include <UiInventorySample/InventorySampleNames.h>
#include <UiInventorySample/InventoryViewModel.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiScreens/ScreenContainerWidget.generated.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWindowHost/Text/FontTextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogPixelSandbox{"UiDemo.PixelCheck"};
// 화면 타입 폐포 모듈이다(동작 표시줄·화면 스택 Widget이 UiWorld·UiScreens에 있다)와 inventory 견본
// 모듈(플러그인)이다.
constexpr StringView SandboxTypeModule = "UiWorld";
constexpr StringView SandboxSampleModules[] = {"UiInventorySample"};
// 도구라 로더 worker·IO worker 수를 고정한다(asset-load-cooked와 같다).
constexpr uint32 SandboxLoaderWorkers = 1;
constexpr uint32 SandboxIoWorkers = 1;
// 에셋 Registry와 장면 Registry의 문맥 id다("UIPXHUD").
constexpr ContextId SandboxAssetContext{0x5549505848554400ull, 1};
constexpr ContextId SandboxSceneContext{0x5549505848554400ull, 2};
// 장면 크기(Sandbox 엔진 창)와 묶을 UI 사용자다.
constexpr uint32 SandboxPixelWidth = 1280;
constexpr uint32 SandboxPixelHeight = 720;
constexpr uint32 SandboxSceneUser = 0;
// 화면 에셋 경로다(UiSampleContent·UiInventorySampleTools의 경로와 같다 — UiDemo는 그 Developer
// 모듈을 링크하지 않는다).
constexpr StringView SandboxHudAssetPath = "/Game/Ui/W_SandboxHud";
constexpr StringView SandboxInventoryAssetPath = "/Game/Ui/W_Inventory";
// HUD 화면 스택 Widget 이름이다(UiSampleContent SandboxHudScreensName과 같다).
constexpr StringView SandboxHudScreensName = "Screens";
// inventory 항목 수와 배치 프레임 수다(엔트리 만들기 → 높이 반영 → 안정).
constexpr usize SandboxInventoryItems = 10000;
constexpr uint32 SandboxInventoryLayoutFrames = 4;

// widget 트리에 글꼴 서비스를 준다(Element를 만들기 전). 오류: Resolve의 오류.
Result<void> ApplyShaper(ObjectRegistry& objects, ObjectHandle widget,
                         const SharedPtr<TextShaper>& shaper) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto user = objects.Resolve<UserWidget>(access, widget);
    if (!user) {
        return Result<void>::Failure(user.Error());
    }

    auto tree = objects.ResolveForWrite<WidgetTree>(access, user.Value().Get().Value()->Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    tree.Value().Get().Value()->SetTextShaper(shaper);
    return Result<void>::Success();
}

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
    return container ? container.Value().Get().Value()->BindPlayer(SandboxSceneUser)
                     : Result<void>::Failure(container.Error());
}

} // namespace

struct SandboxPixelSource::State {
    State(Allocator& allocator, ModuleLoader& modules) noexcept
        : types(allocator, modules, SandboxTypeModule), packageIo(allocator, io),
          scheduler(allocator), worker(scheduler, allocator), manifest(allocator) {
        types.SetExtraModules(Span<const StringView>(SandboxSampleModules));
    }

    // path의 Widget 에셋을 엔트리 에셋까지 Compile한다. 오류(Error 로그와 함께): 경로가 쿠킹에
    // 없음 NotFound, 로드·Compile의 오류.
    Result<SharedPtr<const WidgetTemplate>> Compile(Allocator& allocator, StringView cookRoot,
                                                    StringView path) noexcept;
    // HUD를 만들어 루트 Element를 준다. 오류: Compile·Instantiate·Element 만들기의 오류.
    Result<SharedPtr<Element>> BuildHud(Allocator& allocator, StringView cookRoot) noexcept;
    // 화면 스택에 inventory를 올려 스택을 준다. 오류: BuildHud와 같고 ViewModel 만들기의 오류.
    Result<SharedPtr<Element>> BuildInventory(Allocator& allocator, StringView cookRoot) noexcept;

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
    SharedPtr<TextShaper> shaper;
    RootRef<UserWidget> hud;
    RootRef<UserWidget> inventory;
    RootRef<inventory_sample::InventoryViewModel> model;
    SharedPtr<ScreenStack> stack;
};

SandboxPixelSource::SandboxPixelSource(Allocator& allocator) noexcept
    : allocator_(allocator), root_(allocator) {
    scenes_[HudIndex].scene =
        PixelScene{.name = "SandboxHud", .width = SandboxPixelWidth, .height = SandboxPixelHeight};
    scenes_[InventoryIndex].scene = PixelScene{.name = "Inventory",
                                               .width = SandboxPixelWidth,
                                               .height = SandboxPixelHeight,
                                               .layoutFrames = SandboxInventoryLayoutFrames};
}

SandboxPixelSource::~SandboxPixelSource() noexcept {
    Release();
}

void SandboxPixelSource::Release() noexcept {
    if (!state_) {
        return;
    }

    State& state = *state_;
    if (state.objects) {
        ObjectRegistry& objects = *state.objects;
        ObjectAccessScope scope(objects.OwnerAccess());
        // 스택이 화면 Element의 마지막 강한 참조다. 그대로 빼면 Application이 이미 없어 Element가
        // OnDestruct 없이 떨어지므로 ReleaseElements까지 쥔다.
        SharedPtr<Element> inventoryElement;
        if (!state.inventory.Handle().IsNull()) {
            auto widget =
                objects.Resolve<UserWidget>(objects.OwnerAccess(), state.inventory.Handle());
            if (widget) {
                inventoryElement = widget.Value().Get().Value()->CachedElement();
            }
        }

        // 화면을 스택에서 먼저 뺀다(OnDeactivated가 정상으로 돈다 — 소멸자에 맡기지 않는다).
        if (state.stack) {
            (void)state.stack->ClearScreens();
        }

        // Widget이 Element를 먼저 놓은 뒤 쥔 루트를 놓는다(놓지 않은 채 떨어지면 UserWidget이
        // Warning).
        RootRef<UserWidget>* const widgets[] = {&state.inventory, &state.hud};
        for (RootRef<UserWidget>* held : widgets) {
            if (held->Handle().IsNull()) {
                continue;
            }

            auto widget =
                objects.ResolveForWrite<UserWidget>(objects.OwnerAccess(), held->Handle());
            if (widget) {
                widget.Value().Get().Value()->ReleaseElements();
            }
        }

        inventoryElement = {};
        for (CookedPixelScene& scene : scenes_) {
            scene.root = {};
        }

        state.stack = {};
        state.inventory.Reset();
        state.model.Reset();
        state.hud.Reset();
    }

    state.objects.Reset();
    state.shaper = {};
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

Result<SharedPtr<const WidgetTemplate>>
SandboxPixelSource::State::Compile(Allocator& allocator, StringView cookRoot,
                                   StringView path) noexcept {
    using Compiled = Result<SharedPtr<const WidgetTemplate>>;
    auto id = manager->FindByPath(path);
    if (!id) {
        Log::Error(LogPixelSandbox,
                   "The TestContent cook {Root} has no {Path} ({Error}); write it with "
                   "ui-sample-content and ui-inventory-content and cook again",
                   cookRoot, path, ErrorCodeName(id.Error()));
        return Compiled::Failure(id.Error());
    }

    // Sandbox HUD·inventory와 같은 길이다(template이 그래프 byte를 쥔다).
    AssetManagerWidgetAssetSource source(*manager);
    WidgetTemplateLibrary library(source, allocator);
    WidgetCompileDiagnostic why(allocator);
    auto compiled = library.FindOrCompile(id.Value(), &why);
    if (!compiled) {
        Log::Error(LogPixelSandbox, "{Path} could not be compiled ({Error}, {Why})", path,
                   ErrorCodeName(compiled.Error()), WidgetCompileDiagnosticName(why.code));
    }

    return compiled;
}

Result<SharedPtr<Element>> SandboxPixelSource::State::BuildHud(Allocator& allocator,
                                                               StringView cookRoot) noexcept {
    using Built = Result<SharedPtr<Element>>;
    auto compiled = Compile(allocator, cookRoot, SandboxHudAssetPath);
    if (!compiled) {
        return Built::Failure(compiled.Error());
    }

    ObjectRegistry& scene = *objects;
    ObjectAccessScope scope(scene.OwnerAccess());
    auto instance = compiled.Value()->Instantiate(scene);
    if (!instance) {
        return Built::Failure(instance.Error());
    }

    hud = Move(instance.Value());
    if (auto shaped = ApplyShaper(scene, hud.Handle(), shaper); !shaped) {
        return Built::Failure(shaped.Error());
    }

    // 화면 스택은 Element를 만들기 전에 UI 사용자에 묶는다(ScreenContainerWidget 계약 — Sandbox는
    // PlayerScreenUi::AddScreens가 묶는다). 장면 Application의 사용자 0이다.
    if (auto bound = BindSandboxHudScreens(scene, hud.Handle()); !bound) {
        return Built::Failure(bound.Error());
    }

    auto widget = scene.ResolveForWrite<UserWidget>(scene.OwnerAccess(), hud.Handle());
    return widget ? widget.Value().Get().Value()->TakeElement(scene)
                  : Built::Failure(widget.Error());
}

Result<SharedPtr<Element>> SandboxPixelSource::State::BuildInventory(Allocator& allocator,
                                                                     StringView cookRoot) noexcept {
    using Built = Result<SharedPtr<Element>>;
    auto compiled = Compile(allocator, cookRoot, SandboxInventoryAssetPath);
    if (!compiled) {
        return Built::Failure(compiled.Error());
    }

    ObjectRegistry& scene = *objects;
    const ObjectAccessContext access = scene.OwnerAccess();
    ObjectAccessScope scope(access);
    auto items = scene.NewObject<inventory_sample::InventoryViewModel>(
        access, GeneratedType<inventory_sample::InventoryViewModel>::Id());
    if (!items) {
        return Built::Failure(items.Error());
    }

    model = Move(items.Value());
    if (auto filled = inventory_sample::InventoryViewModel::Populate(scene, access, model.Handle(),
                                                                     SandboxInventoryItems);
        !filled) {
        return Built::Failure(filled.Error());
    }

    auto instance = compiled.Value()->Instantiate(scene);
    if (!instance) {
        return Built::Failure(instance.Error());
    }

    inventory = Move(instance.Value());
    if (auto shaped = ApplyShaper(scene, inventory.Handle(), shaper); !shaped) {
        return Built::Failure(shaped.Error());
    }

    {
        auto widget = scene.ResolveForWrite<UserWidget>(access, inventory.Handle());
        auto set = widget ? widget.Value().Get().Value()->SetViewModel(
                                scene, inventory_sample::InventoryViewModelName, model.Handle())
                          : Result<void>::Failure(widget.Error());
        if (!set) {
            return Built::Failure(set.Error());
        }
    }

    auto made = SharedPtr<ScreenStack>::TryMake(allocator, scene, SandboxSceneUser);
    if (!made) {
        return Built::Failure(made.Error());
    }

    stack = Move(made.Value());
    if (auto added = stack->AddScreen(inventory.Handle()); !added) {
        return Built::Failure(added.Error());
    }

    return Built::Success(SharedPtr<Element>(stack));
}

Result<bool> SandboxPixelSource::Load(ModuleLoader& modules, FontText& font) noexcept {
    if (loadCalled_) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    loadCalled_ = true;
    auto opened = Open(modules, font);
    if (!opened) {
        Release();
        for (CookedPixelScene& scene : scenes_) {
            scene.failed = true;
        }

        return opened;
    }

    if (!opened.Value()) {
        return opened;
    }

    Result<SharedPtr<Element>> built[SceneCount] = {
        state_->BuildHud(allocator_, root_.View()),
        state_->BuildInventory(allocator_, root_.View())};
    for (usize index = 0; index < SceneCount; ++index) {
        CookedPixelScene& scene = scenes_[index];
        if (built[index]) {
            scene.root = Move(built[index].Value());
            continue;
        }

        Log::Error(LogPixelSandbox, "The {Scene} pixel scene could not be built ({Error})",
                   scene.scene.name, ErrorCodeName(built[index].Error()));
        scene.failed = true;
    }

    return opened;
}

Result<bool> SandboxPixelSource::Open(ModuleLoader& modules, FontText& font) noexcept {
    const StringView profile = ResolveRuntimeProfile(StringView());
    if (auto found = RepositoryPath(SandboxPixelCookDirectory, root_); !found) {
        Log::Error(LogPixelSandbox, "The TestContent cook directory could not be found ({Error})",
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
        Log::Error(LogPixelSandbox, "The cooked manifest {Path} could not be read ({Error})",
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
    AssetDiagnostic diagnostic;
    auto manifest = ReadCookedManifest(allocator_, bytes.View(), &diagnostic);
    if (!manifest) {
        Log::Error(LogPixelSandbox, "The cooked manifest {Path} is not valid ({Error})",
                   manifestPath.View(), ErrorCodeName(manifest.Error()));
        return Result<bool>::Failure(manifest.Error());
    }

    state.manifest = Move(manifest.Value());
    if (auto started = state.types.Start(); !started) {
        Log::Error(LogPixelSandbox, "The screen type modules could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        return Result<bool>::Failure(started.Error());
    }

    // 로더 구성(EngineAssets 11.8절 4 순서): IO → 실행기 → AssetManager.
    if (auto started = state.io.Start(platform::DefaultAsyncIoBackend(), SandboxIoWorkers);
        !started) {
        Log::Error(LogPixelSandbox, "The screen loader IO could not be started");
        return Result<bool>::Failure(ErrorCode::IoError);
    }

    state.ioStarted = true;
    WorkerSchedulerConfig schedulerConfig;
    schedulerConfig.workerCount = SandboxLoaderWorkers;
    if (auto started = state.scheduler.Start(schedulerConfig); !started) {
        Log::Error(LogPixelSandbox, "The screen loader workers could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        return Result<bool>::Failure(started.Error());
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
    config.registryContext = SandboxAssetContext;
    config.registryOptions.names = &state.types.Names();
    auto manager = UniquePtr<AssetManager>::TryMake(allocator_, config);
    if (!manager) {
        return Result<bool>::Failure(manager.Error());
    }

    state.manager = Move(manager.Value());
    AssetManager& assets = *state.manager;
    if (auto initialized = assets.Initialize(&diagnostic); !initialized) {
        Log::Error(LogPixelSandbox, "The screen asset manager could not be initialized ({Error})",
                   ErrorCodeName(initialized.Error()));
        return Result<bool>::Failure(initialized.Error());
    }

    RegistryOptions options;
    options.names = &state.types.Names();
    auto objects = UniquePtr<ObjectRegistry>::TryMake(allocator_, allocator_, state.types.Types(),
                                                      SandboxSceneContext, options);
    if (!objects) {
        return Result<bool>::Failure(objects.Error());
    }

    auto shaper = SharedPtr<FontTextShaper>::TryMake(allocator_, allocator_, font);
    if (!shaper) {
        return Result<bool>::Failure(shaper.Error());
    }

    state.objects = Move(objects.Value());
    state.shaper = Move(shaper.Value());
    return Result<bool>::Success(true);
}

} // namespace rocks::ui
