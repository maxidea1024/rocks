#pragma once

#include "ExchangeImportTestSupport.h"

#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/CookedPackageIo.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/AsyncFile.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// golden 묶음을 임포트한 프로젝트를 쿠킹하고 AssetManager로 여는 시험
// 도구다(Docs/Design/UnrealExchange 21.7절, 23.7절).
//
// 사용 예:
//   REQUIRE(CookScene(tool, scene, engine, "BlendGolden", {&BlendCook::Register, &cook}));
//   CookedAssets assets(allocator, "BlendGolden");
//   REQUIRE(assets.Start(scene));
//   auto lease = assets.manager->LoadBlocking(request, "blend-golden-test");
namespace rocks::exchange_test {

// 쿠킹한 콘텐츠를 여는 AssetManager의 ObjectRegistry 문맥이다.
inline constexpr ContextId CookedAssetsContext{0x4d4f4e5441474547ull, 1};
inline constexpr usize CookedManifestMaxBytes = 1024 * 1024;

// scene의 /Game/ 전부를 셰이더 없는 대상 프로필 profile로 쿠킹한다. engine은 빈 임시 엔진
// 디렉터리다(저장소의 Engine/Saved를 건드리지 않는다). 엔진 플러그인이 없으므로 프로젝트의
// 플러그인을 끈다. 실패하면 명령의 출력을 찍고 거짓이다.
inline bool CookScene(Tool& tool, Scene& scene, Scene& engine, StringView profile,
                      commandlet_host::AssetCookProcessorSetup processors) noexcept {
    StringBuilder<256> profileFile(scene.allocator);
    StringBuilder<256> profileArgument(scene.allocator);
    if (!engine.ready || !profileFile.TryAppendFormat("Config/TargetProfiles/{}.json5", profile) ||
        !profileArgument.TryAppendFormat("--profile={}", profile) ||
        !engine.WriteText(profileFile.View(), "{}\n") ||
        !engine.WriteText("Config/EngineContent.json5", "{\"requiredAssets\": []}\n") ||
        !scene.WriteText("Config/CookSettings.json5", "{\"alwaysCook\": [\"/Game/\"]}\n") ||
        !scene.WriteText("Scene.rocksproject", PlainProjectDescriptor)) {
        return false;
    }

    tool.assets.engineDirectory = engine.root.Root();
    tool.assets.cookProcessors = processors;
    const StringView arguments[] = {profileArgument.View(), scene.project.View()};
    if (tool.Call(&commandlet_host::RunAssetCookCommand, &tool.assets, arguments) != 0) {
        tool.Print("asset-cook");
        return false;
    }

    return true;
}

// scene의 쿠킹 결과를 읽는 AssetManager다. asset-load-cooked 명령과 같은 구성이다. profile은
// CookScene에 준 이름이고 이 객체보다 오래 살아야 한다.
struct CookedAssets {
    CookedAssets(Allocator& allocator, StringView profile) noexcept
        : allocator(allocator), profile(profile), types(allocator, test::ProcessModules()),
          root(allocator), io(allocator, files), scheduler(allocator),
          worker(scheduler, allocator) {
    }

    ~CookedAssets() {
        if (manager) {
            CHECK(manager->Shutdown().IsOk());
            manager.Reset();
        }

        if (schedulerStarted) {
            CHECK(scheduler.Shutdown().IsOk());
        }

        if (filesStarted) {
            (void)files.Shutdown();
        }
    }

    bool Start(const Scene& scene) noexcept {
        StringBuilder<1024> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!types.Start() ||
            !root.TryAppendFormat("{}/Saved/Cooked/{}", scene.root.Root(), profile) ||
            !path.TryAppendFormat("{}/{}", root.View(), CookedManifestFileName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), CookedManifestMaxBytes,
                           bytes, existed) ||
            !existed) {
            return false;
        }

        auto read = ReadCookedManifest(allocator, bytes.View());
        if (!read) {
            return false;
        }

        manifest = Move(read.Value());
        filesStarted = static_cast<bool>(files.Start(platform::DefaultAsyncIoBackend(), 1));
        WorkerSchedulerConfig workers;
        workers.workerCount = 1;
        schedulerStarted = filesStarted && scheduler.Start(workers).IsOk();
        if (!schedulerStarted) {
            return false;
        }

        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types.Types();
        config.loader.manifest = &*manifest;
        config.loader.cookedRoot = root.View();
        config.loader.runtimeProfile = profile;
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = CookedAssetsContext;
        config.registryOptions.names = &types.Names();
        auto created = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!created) {
            return false;
        }

        manager = Move(created.Value());
        return manager->Initialize().IsOk();
    }

    Allocator& allocator;
    StringView profile;
    AssetTypeSession types;
    StringBuilder<512> root;
    Optional<CookedManifest> manifest;
    platform::AsyncIoContext files;
    AsyncCookedPackageIo io;
    WorkerScheduler scheduler;
    WorkerSchedulerLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    bool filesStarted = false;
    bool schedulerStarted = false;
};

} // namespace rocks::exchange_test
