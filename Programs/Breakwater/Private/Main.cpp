#include "Host.h"

#if ROCKS_BUILD_RELEASE && __has_include("LocalContentKey.h")
#include "LocalContentKey.h"
#endif

#include <Collision/CollisionSettings.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <D3D12Graphics/D3D12Device.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <HostConfig/HostSettings.h>
#include <Launch/Application.h>
#include <Launch/EntryPoint.h>
#include <LogHost/LogHost.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/File.h>
#include <RenderBase/CookedManifestShaderLibraries.h>
#include <WorldIntegration/Rendering/RenderSceneEngineSubsystem.h>

namespace {

using namespace rocks;

constexpr LogCategory LogBreakwater{"Breakwater"};

Result<void> RegisterSettingsTypes(ModuleRegistration& registration) noexcept {
    if (auto collision = RegisterCollisionTypes(registration); !collision) {
        return collision;
    }

    return RegisterPhysicsTypes(registration);
}

bool RunStation(Allocator& allocator, ModuleLoader& modules, HostSettings& settings,
                render::EngineShaderHost& shaders, bool capture, bool gi, bool benchmark,
                breakwater::Scene scene) noexcept {
    platform::WindowDesc desc;
    desc.title = capture ? "Rocks | Capture (fixed camera)" : "Rocks | Breakwater 07";
    const bool citadel = scene == breakwater::Scene::Citadel;
    desc.width = capture ? breakwater::Capture::Width : citadel ? 1280 : 1920;
    desc.height = capture ? breakwater::Capture::Height : citadel ? 720 : 1080;
    desc.frame = platform::WindowFrame::System;
    desc.resizable = !capture;
    desc.centerInWorkArea = !capture;
    auto window = platform::Window::Create(allocator, desc);
    if (!window) {
        Log::Error(LogBreakwater, "Window creation failed: {Error}", ErrorCodeName(window.Error()));
        return false;
    }

    auto device = graphics::CreateD3D12Device(allocator, graphics::DeviceDesc{});
    if (!device) {
        Log::Error(LogBreakwater, "D3D12 device creation failed: {Error}",
                   ErrorCodeName(device.Error()));
        return false;
    }

    breakwater::Host host(allocator, capture, gi, benchmark, scene);
    Engine engine(allocator);
    const EngineSubsystemType systems[] = {EngineAssetsSubsystemType(),
                                           RenderSceneEngineSubsystemType()};
    EngineConfig config;
    config.hooks = &host;
    if (capture) {
        config.fixedFrameDeltaSeconds = 1.0 / breakwater::Capture::TickRate;
    }
    config.modules = &modules;
    config.settings = &settings.Context();
    config.subsystems = Span<const EngineSubsystemType>(systems);
    if (!engine.Initialize(config)) {
        return false;
    }

    auto* assets = engine.GetSubsystem<EngineAssetsSubsystem>();
    if (!assets) {
        (void)engine.Shutdown();
        return false;
    }

    // 엔진 종료 중에도 렌더 스레드가 라이브러리를 참조할 수 있다.
    auto source = render::CookedManifestShaderLibraries::TryCreate(
        allocator, platform::PhysicalFileSystem(), assets->Manifest(), assets->CookedRoot());
    if (!source || !shaders.AttachCookedLibraries(*source.Value())) {
        Log::Error(LogBreakwater, "Missing shader libraries in {Root}", assets->CookedRoot());
        (void)engine.Shutdown();
        return false;
    }

    const bool ran = shaders.Freeze() &&
                     host.Start(engine, *window.Value(), *device.Value(), shaders) &&
                     engine.Run().IsOk() && !host.Failed();
    const auto stopped = engine.Shutdown();
    shaders.DetachCookedLibraries(*source.Value());
    return ran && stopped.IsOk();
}

int Run(launch::ApplicationContext& context) noexcept {
#if ROCKS_BUILD_RELEASE
#if defined(BREAKWATER_LOCAL_CONTENT_KEY)
    static const auto key = ParseTrustedContentKey(BREAKWATER_LOCAL_CONTENT_KEY);
    static const auto scope = MakeContentScope("Breakwater", "local");
    if (!key || !scope) {
        return 1;
    }

    static const TrustedContentKey keys[] = {key.Value()};
    static const ContentTrust trust{keys, 1, scope.Value()};
    EngineAssetsSubsystem::SetContentTrust(&trust);
#else
    Log::Error(LogBreakwater, "Run Art/sign_local.py before building Breakwater Release");
    return 1;
#endif
#endif
    auto& allocator = context.DefaultAllocator();
    auto& modules = context.Modules();
    HostSettings settings(allocator);
    char directory[4096]{};
    auto found = FindEngineDirectory(Span<char>(directory));
    if (!found || !context.ToolLog()) {
        return 1;
    }

    HostSettingsOptions boot;
    boot.modules = &modules;
    boot.registerModuleTypes = &RegisterSettingsTypes;
    boot.engineDir = StringView(directory, found.Value());
    EngineAssetsSubsystem::SetEngineOnlyDirectory(boot.engineDir);
    String root(allocator);
    const StringView cooked = IsReleaseBuild
                                  ? "/../Programs/Breakwater/Station/Saved/Release/Windows"
                                  : "/../Programs/Breakwater/Station/Saved/Cooked/Windows";
    if (!root.TryAppend("--set=asset.cooked_root=") || !root.TryAppend(boot.engineDir) ||
        !root.TryAppend(cooked)) {
        return 1;
    }

    // 일광이 실내로 들어올 때 확산 간접광이 실제로 계산되도록 한다. 사용자 지정값이 우선한다.
    // Lambert 확산 반사에서 입사 조도를 방사휘도로 변환한다(albedo × E / π).
    using breakwater::Scene;
    Scene scene = Scene::Station;
    for (const auto argument : context.Arguments()) {
        if (argument == "--gi-room") {
            scene = Scene::Showroom;
        } else if (argument == "--citadel") {
            scene = Scene::Citadel;
        }
    }

    const bool room = scene == Scene::Showroom;
    const bool castle = scene == Scene::Citadel;

    bool capture = false;
    bool gi = true;
    bool benchmark = false;
    for (const auto argument : context.Arguments()) {
        if (argument == "--capture-shutter") {
            capture = true;
        } else if (argument == "--no-gi") {
            gi = false;
        } else if (argument == "--benchmark") {
            benchmark = true;
        }
    }

    if (capture && scene == Scene::Citadel) {
        Log::Error(LogBreakwater, "--capture-shutter cannot be combined with --citadel");
        return 1;
    }

    const StringView defaults[] = {root.View(), "--set=render.path=1",
                                   room ? "--set=render.volumetric_fog.grid_pixel_size=10"
                                        : "--set=render.volumetric_fog.grid_pixel_size=16",
                                   "--set=render.voxel_gi.integration_mode=1",
                                   room ? "--set=render.voxel_gi.bounces=2"
                                        : "--set=render.voxel_gi.bounces=1",
                                   "--set=render.voxel_gi.injection_multiplier=0.318309886",
                                   castle ? "--set=render.voxel_gi.min_voxel_size=240"
                                   : room ? "--set=render.voxel_gi.min_voxel_size=20"
                                          : "--set=render.voxel_gi.min_voxel_size=25",
                                   "--set=render.voxel_gi.cone_max_length=2400",
                                   // 비교실은 최소 단계에서 12.8m, 마지막 단계에서 102.4m를 덮는다.
                                   (room || castle) ? "--set=render.voxel_gi.pages_per_axis=4"
                                                    : "--set=render.voxel_gi.pages_per_axis=8",
                                   (room || castle) ? "--set=render.voxel_gi.brick_pool=128"
                                                    : "--set=render.voxel_gi.brick_pool=256",
                                   "--set=render.voxel_gi.brick_updates_per_frame=2"};
    if (!settings.Initialize(boot) || !settings.LoadFiles() ||
        !settings.ApplyCommandLine(Span<const StringView>(defaults)) ||
        !settings.ApplyCommandLine(context.Arguments()) || !settings.CompleteStartup()) {
        return 1;
    }

    auto& services = modules.Services();
    render::EngineShaderHost shaders(allocator);
    if (!services.Register(settings.Context())) {
        return 1;
    }

    if (!services.Register(*context.ToolLog())) {
        (void)services.Unregister(settings.Context());
        return 1;
    }

    bool success = false;
    if (shaders.Attach(services)) {
        if (modules.StartPhase(LoadingPhase::PostConfigInit).IsOk()) {
            success =
                RunStation(allocator, modules, settings, shaders, capture, gi, benchmark, scene);
        }

        modules.ShutdownGroup(ModuleGroup::Host);
        shaders.Detach(services);
    }

    (void)services.Unregister(*context.ToolLog());
    (void)services.Unregister(settings.Context());
    return success ? 0 : 1;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "Breakwater",
        .kind = launch::ApplicationKind::EngineHost,
        .settings = {.toolLogging = launch::ToolLogging::Stderr},
        .run = &Run};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
