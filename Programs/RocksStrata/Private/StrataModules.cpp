#include "StrataModules.h"

#include "StrataLog.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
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
                                               "EditorFont",
                                               "EditorTextureGraph",
                                               "EditorAudio",
                                               "EditorThumbnails",
                                               "EditorProceduralMesh",
                                               "EditorAnimation",
                                               "TranslationEditor",
                                               "EditorInputActions",
                                               "LevelMeshBatchingEditor",
                                               "EditorCurves"};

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

// 이름으로 싣는 셸, 런타임, 기능 모듈의 수다. loads의 칸은 부르는 쪽이 이 수에 플러그인 모듈의 수를
// 더해 잡는다.
constexpr usize StrataNamedModuleCount = 1 + Span<const StringView>(StrataRuntimeModules).Size() +
                                         Span<const StringView>(StrataFeatureModules).Size();

// 에디터가 이름으로 싣는 모듈인가.
bool IsNamedModule(StringView module) noexcept {
    if (module == EditorShell::ModuleName) {
        return true;
    }

    for (const StringView runtime : StrataRuntimeModules) {
        if (module == runtime) {
            return true;
        }
    }

    for (const StringView feature : StrataFeatureModules) {
        if (module == feature) {
            return true;
        }
    }

    return false;
}

// 켠 플러그인과 연 프로젝트의 PostEngineInit 모듈을 plugins에 모은다(Docs/Design/BuildTargets
// 3.13절). 이름으로 싣는 엔진 모듈도 같은 단계의 행일 수 있으므로(셸, 플러그인이 기대는 기능 모듈)
// 뺀다. 시작 화면이 같은 모듈을 두 번 세지 않는다. 할당에 실패하면 거짓이다.
bool FindPluginModules(const ModuleLoader& modules, Array<StringView>& plugins) noexcept {
    auto listed = modules.AppendPhaseModules(LoadingPhase::PostEngineInit, plugins);
    if (!listed) {
        Log::Error(LogRocksStrata, "The plugin modules could not be listed ({Error})",
                   StringView(ErrorCodeName(listed.Error())));
        return false;
    }

    for (usize index = plugins.Size(); index > 0; --index) {
        if (IsNamedModule(plugins[index - 1])) {
            // index는 늘 범위 안이라 실패하지 않는다.
            (void)plugins.TryRemoveAt(index - 1);
        }
    }

    return true;
}

// 셸, 런타임, 기능 모듈과 plugins를 차례로 싣는다.
int LoadEditorModules(ModuleLoader& modules, Span<const StringView> plugins,
                      splash::StartupModuleLoads& loads) noexcept {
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

    // 플러그인 모듈은 셸과 기능 모듈을 찾아 창과 모드를 등록하므로 마지막이다. 덧붙는 기능이라 싣지
    // 못해도 에디터는 뜬다.
    for (const StringView plugin : plugins) {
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
                      graphics::GraphicsBackendRegistry& registry, Allocator& allocator) noexcept {
    Array<StringView> plugins(allocator);
    if (!FindPluginModules(modules, plugins)) {
        return FeatureLoadFailed;
    }

    splash::StartupModuleLoads loads(1 + StrataNamedModuleCount + plugins.Size());
    loads.Loading(graphics::BackendModuleName(backend));
    if (const int failed = LoadStrataGraphicsBackend(modules, backend, registry); failed != 0) {
        return failed;
    }

    return LoadEditorModules(modules, plugins.View(), loads);
}

int LoadStrataEditorModules(ModuleLoader& modules, Allocator& allocator) noexcept {
    Array<StringView> plugins(allocator);
    if (!FindPluginModules(modules, plugins)) {
        return FeatureLoadFailed;
    }

    splash::StartupModuleLoads loads(StrataNamedModuleCount + plugins.Size());
    return LoadEditorModules(modules, plugins.View(), loads);
}

} // namespace rocks::editor
