#include "StrataModules.h"

#include "StrataLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <EditorShellApi/EditorShell.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <ModuleLoader/ModuleLoader.h>
#include <SplashScreen/StartupModuleLoads.h>

namespace rocks::editor {

namespace {

// 호스트 종료 코드다(Main.cpp의 나머지와 겹치지 않는다).
constexpr int ShellLoadFailed = 21;
constexpr int GraphicsBackendLoadFailed = 23;
constexpr int FeatureLoadFailed = 25;

// 셸과 함께 적재하는 기능 모듈이다(Docs/Design/RocksStrata 22장 STD46 — 각 모듈이 Startup에서 셸
// 확장을 등록한다). 셸 뒤·Freeze 앞에 적재한다(동적 폐포 모듈의 셰이더 타입 등록 자리).
constexpr StringView StrataFeatureModules[] = {"AssetBrowser",
                                               "LevelEditor",
                                               "Inspector",
                                               "SettingsEditor",
                                               "GraphView",
                                               "VirtualTextureEditor",
                                               "TerrainEditor",
                                               "EditorMaterial",
                                               "SkeletonView",
                                               "EditorMesh",
                                               "EditorTexture",
                                               "EditorTextureGraph",
                                               "EditorAudio",
                                               "EditorThumbnails",
                                               "EditorProceduralMesh",
                                               "EditorAnimation",
                                               "TranslationEditor",
                                               "EditorInputActions",
                                               "LevelMeshBatchingEditor",
                                               "EditorCurves"};

// 기본으로 켜진 엔진 에디터 플러그인의 모듈이다. 기능 모듈 뒤에 싣고, 플러그인을 끈 빌드에서는(모듈
// 표에 없다) 건너뛴다. 덧붙는 기능이라 싣지 못해도 에디터는 뜬다.
constexpr StringView StrataPluginModules[] = {"EditorAgent"};

// 에디터가 싣는 엔진 런타임 리플렉션 모듈이다(40.14절 7 — UE 에디터가 엔진 런타임 모듈을 시작
// 때 싣는 것과 같다). 셸 뒤·기능 모듈 앞에 시작해 Freeze 전에 타입·설정 절·셰이더 타입이
// 갖춰진다. TerrainMaterial은 런타임 모듈이 아니지만 여기서 싣는다: 첫 머티리얼 창과 첫 쿠킹 전에
// 지형 노드를 등록한다(Docs/Design/Terrain 14.6.3절).
constexpr StringView StrataRuntimeModules[] = {
    "Abilities",         "AbilityCues",
    "AbilityFeatures",   "Ai",
    "AnimationDebug",    "DynamicMeshFramework",
    "EngineAudio",       "EnginePlume",
    "GameFeatures",      "GameplayAudio",
    "GameplayDebugger",  "GameplayInteractions",
    "GameplayStateTree", "ModularGameplay",
    "NetGame",           "Plume",
    "PlumeRender",       "PlumeSchema",
    "ProceduralMesh",    "SaveGame",
    "ScriptRuntime",     "ScriptWorld",
    "SmartObjects",      "StateTree",
    "StaticLighting",    "StaticLightingWorld",
    "SubtitleUi",        "Terrain",
    "TerrainMaterial",   "UiBudgetModels",
    "UiScreens",         "UiWebBrowser",
    "UiWidget",          "UiWorld",
    "WorldConditions",   "WorldIntegration",
    "WorldStreaming",
};

// 셸, 런타임, 기능, 플러그인 모듈을 싣는다. loads의 칸은 부르는 쪽이 이 수만큼 잡는다.
constexpr usize StrataEditorModuleCount = 1 + Span<const StringView>(StrataRuntimeModules).Size() +
                                          Span<const StringView>(StrataFeatureModules).Size() +
                                          Span<const StringView>(StrataPluginModules).Size();

int LoadEditorModules(ModuleLoader& modules, splash::StartupModuleLoads& loads) noexcept {
    loads.Loading(EditorShell::ModuleName);
    const ModuleLoadReport loaded = modules.Load(EditorShell::ModuleName);
    if (!loaded.IsOk()) {
        Log::Error(LogRocksStrata,
                   "The shell module could not load: {Module} at {Stage}: {Message}",
                   StringView(loaded.failed), StringView(loaded.stage), StringView(loaded.message));
        return ShellLoadFailed;
    }

    for (const StringView runtime : StrataRuntimeModules) {
        loads.Loading(runtime);
        const ModuleLoadReport runtimeLoaded = modules.Load(runtime);
        if (!runtimeLoaded.IsOk()) {
            Log::Error(LogRocksStrata,
                       "The runtime module {Runtime} could not load: {Module} at {Stage}: "
                       "{Message}",
                       runtime, StringView(runtimeLoaded.failed), StringView(runtimeLoaded.stage),
                       StringView(runtimeLoaded.message));
            return FeatureLoadFailed;
        }
    }

    for (const StringView feature : StrataFeatureModules) {
        loads.Loading(feature);
        const ModuleLoadReport featureLoaded = modules.Load(feature);
        if (!featureLoaded.IsOk()) {
            Log::Error(LogRocksStrata,
                       "The feature module {Feature} could not load: {Module} at {Stage}: "
                       "{Message}",
                       feature, StringView(featureLoaded.failed), StringView(featureLoaded.stage),
                       StringView(featureLoaded.message));
            return FeatureLoadFailed;
        }
    }

    for (const StringView plugin : StrataPluginModules) {
        if (!modules.State(plugin).HasValue()) {
            continue;
        }

        loads.Loading(plugin);
        const ModuleLoadReport pluginLoaded = modules.Load(plugin);
        if (!pluginLoaded.IsOk()) {
            Log::Error(LogRocksStrata,
                       "The plugin module {Plugin} could not load: {Module} at {Stage}: {Message}",
                       plugin, StringView(pluginLoaded.failed), StringView(pluginLoaded.stage),
                       StringView(pluginLoaded.message));
        }
    }

    return 0;
}

} // namespace

StringView StrataBuildConfiguration() noexcept {
    return ROCKS_BUILD_DEBUG ? "Debug" : ROCKS_BUILD_DEVELOPMENT ? "Development" : "Release";
}

int LoadStrataGraphicsBackend(ModuleLoader& modules, graphics::Backend backend,
                              graphics::GraphicsBackendRegistry& registry) noexcept {
    const StringView backendModule = graphics::BackendModuleName(backend);
    const ModuleLoadReport backendLoaded = modules.Load(backendModule);
    if (!backendLoaded.IsOk() || registry.Factory(backend) == nullptr) {
        Log::Error(LogRocksStrata,
                   "The graphics backend module {Module} could not provide a device factory "
                   "({Message})",
                   backendModule, StringView(backendLoaded.message));
        return GraphicsBackendLoadFailed;
    }

    return 0;
}

int LoadStrataModules(ModuleLoader& modules, graphics::Backend backend,
                      graphics::GraphicsBackendRegistry& registry) noexcept {
    splash::StartupModuleLoads loads(1 + StrataEditorModuleCount);
    loads.Loading(graphics::BackendModuleName(backend));
    if (const int failed = LoadStrataGraphicsBackend(modules, backend, registry); failed != 0) {
        return failed;
    }

    return LoadEditorModules(modules, loads);
}

int LoadStrataEditorModules(ModuleLoader& modules) noexcept {
    splash::StartupModuleLoads loads(StrataEditorModuleCount);
    return LoadEditorModules(modules, loads);
}

} // namespace rocks::editor
