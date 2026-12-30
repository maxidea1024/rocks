#pragma once

#include "../../EditorAssetSource/Tests/EditorAssetSourceTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetPrepareService.h>
#include <Config/ConfigContext.h>
#include <EditorAssetSourceHost/EditorAssetSourceHost.h>
#include <MaterialCook/MaterialShaderBundleTable.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 원천 호스트 시험 장면이다(Docs/Design/RocksStrata 39.4절 ES2): 원천 시험 장면(메모리 파일
// 시스템의 프로젝트) 위에 엔진 설정 파일 둘(호스트 프로필 Windows — Vulkan 하나, 엔진 콘텐츠),
// 처리기가 받을 빈 설정 문맥, fixture 등록 칸(받은 표를 기록)을 둔다. 장면은 DB 잠금을 놓는다
// (호스트가 Initialize 동안 잡는다).
namespace rocks::editor_source_host_test {

using namespace rocks::editor_source_test;

inline constexpr StringView HostEngineConfig = "Engine/Config";
inline constexpr StringView HostProfileFile = "Engine/Config/TargetProfiles/Windows.json5";
inline constexpr StringView HostEngineContentFile = "Engine/Config/EngineContent.json5";
inline constexpr const char* HostProfileText =
    "{\"graphicsBackends\": [\"Vulkan\"], \"shaderFormats\": {\"Vulkan\": {\"formats\": "
    "[\"VK_SM6\"]}}}";
inline constexpr const char* HostEngineContentText = "{\"requiredAssets\": []}";
inline constexpr ContextId HostSettingsContext{0x484f535453455431ull, 1};

inline Span<const uint8> HostText(const char* text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text), strlen(text));
}

// fixture 등록 칸의 state다(호스트가 부른 표와 횟수를 기록한다).
struct HostFixtureState {
    explicit HostFixtureState(Allocator& allocator) noexcept : bundles(allocator) {
        ready = shader::SetShaderFormatFactsId(facts[0], DeviceFormats[0]);
        facts[0].platformClasses = shader::ShaderPlatformClassPc;
    }

    AssetTypeHookTable* hookTable = nullptr;
    uint32 hookCalls = 0;
    CookProcessorTable* processorTable = nullptr;
    uint32 processorCalls = 0;
    uint32 partsCalls = 0;
    // 원천 전용 머티리얼 처리기 재료 대신이다(구독자 desc로 간다).
    MaterialShaderBundleTable bundles;
    shader::ShaderFormatFacts facts[1]{};
    bool ready = false;
};

inline Result<void> HostFixtureHooks(void* state, AssetTypeHookTable& table,
                                     Array<AssetTypeHookRegistration>&) noexcept {
    HostFixtureState& fixture = *static_cast<HostFixtureState*>(state);
    fixture.hookTable = &table;
    ++fixture.hookCalls;
    return Result<void>::Success();
}

// 처리기를 걸지 않는다(원천은 표의 기본 처리기로 쿠킹한다 — 원천 시험 장면과 같다).
inline Result<void> HostFixtureProcessors(void* state, CookProcessorTable& table) noexcept {
    HostFixtureState& fixture = *static_cast<HostFixtureState*>(state);
    fixture.processorTable = &table;
    ++fixture.processorCalls;
    return Result<void>::Success();
}

inline EditorSourceMaterialParts HostFixtureParts(void* state) noexcept {
    HostFixtureState& fixture = *static_cast<HostFixtureState*>(state);
    ++fixture.partsCalls;
    EditorSourceMaterialParts parts;
    parts.table = &fixture.bundles;
    parts.formats = Span<const shader::ShaderFormatFacts>(fixture.facts);
    return parts;
}

// 처리기가 받을 빈 설정 문맥이다(fixture 등록은 읽지 않는다 — 호스트 필수 칸).
struct HostBareSettings {
    explicit HostBareSettings(Allocator& allocator) noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, HostSettingsContext, Options(names)) {
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        ready = names.Initialize() && made && made.Value()->Initialize();
        if (made) {
            context = Move(made.Value());
        }
    }

    ~HostBareSettings() {
        context.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions Options(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> context;
    bool ready = false;
};

struct HostScene {
    HostScene(AssetEnv& sceneEnv, const char* tag) noexcept
        : env(sceneEnv), source(sceneEnv, tag), settings(sceneEnv.allocator),
          fixture(sceneEnv.allocator), engineConfig(sceneEnv.allocator) {
        MemoryFileSystem& files = source.project.files;
        source.project.lock.Release();
        // 메모리 파일 시스템은 배치 루트 기준이라 호스트에는 절대 경로를 준다.
        const bool pathMade = engineConfig.TryAppend(source.project.layout.Root()) &&
                              engineConfig.TryAppend("/") &&
                              engineConfig.TryAppend(HostEngineConfig);
        ready = pathMade && test::ProcessModules().Load("AssetTestFixtures").IsOk() &&
                source.ready && settings.ready && fixture.ready && files.AddDirectory("Engine") &&
                files.AddDirectory(HostEngineConfig) &&
                files.AddDirectory("Engine/Config/TargetProfiles") &&
                files.AddFile(HostProfileFile, HostText(HostProfileText)) &&
                files.AddFile(HostEngineContentFile, HostText(HostEngineContentText));
    }

    EditorAssetSourceHostDesc Desc() noexcept {
        EditorAssetSourceHostDesc desc;
        desc.modules = &test::ProcessModules();
        desc.types = &env.types;
        desc.names = &env.names;
        desc.files = &source.project.files;
        desc.layout = &source.project.layout;
        desc.index = &source.project.index;
        desc.configRegistry = env.source.Get();
        desc.configAccess = env.source->OwnerAccess();
        desc.engineConfigDirectory = engineConfig.View();
        desc.settings = settings.context.Get();
        desc.deviceBackend = DeviceBackend;
        desc.deviceShaderFormat = DeviceFormats[0];
        desc.platform = "Windows";
        desc.typeHooks.registerHooks = &HostFixtureHooks;
        desc.typeHooks.state = &fixture;
        desc.cookProcessors.registerProcessors = &HostFixtureProcessors;
        desc.cookProcessors.state = &fixture;
        desc.cookProcessors.materialParts = &HostFixtureParts;
        // 메모리 파일 시스템이고 그 자리 Tick 결과를 단언한다(22.4.2 9 AS5f3c).
        desc.prepareMode = EditorPrepareMode::Inline;
        return desc;
    }

    // 프로필 파일을 text로 바꾼다.
    bool WriteProfile(const char* text) noexcept {
        source.project.files.Remove(HostProfileFile);
        return static_cast<bool>(source.project.files.AddFile(HostProfileFile, HostText(text)));
    }

    // 다른 잠금 객체가 DB 잠금을 잡을 수 있는지다(호스트가 놓았는지).
    bool DatabaseLockFree() noexcept {
        AssetDatabaseLock other;
        const bool acquired = static_cast<bool>(other.Acquire(source.project.layout, 0));
        other.Release();
        return acquired;
    }

    // 프로세스 서비스 표의 준비 서비스다(없으면 null).
    static AssetPrepareService* Service() noexcept {
        return test::ProcessModules().Services().Find<AssetPrepareService>();
    }

    AssetEnv& env;
    SourceScene source;
    HostBareSettings settings;
    HostFixtureState fixture;
    // 호스트에 줄 엔진 설정 디렉터리(배치 루트/Engine/Config)다.
    String engineConfig;
    bool ready = false;
};

} // namespace rocks::editor_source_host_test
