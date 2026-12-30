#pragma once

#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <AssetRuntime/Tests/SavedEntriesPreparer.h>

#include <AssetRuntime/AssetManager.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.h>
#include <WorldIntegration/Textures/SparseVolumeTextureRenderCache.h>

// 쿠킹한 SVT 패키지 byte를 런타임 길로 읽는 시험 장면이다(Docs/Design/Renderer 48.9절 10): 손으로
// 돌리는 로더 IO·worker·gate 범위 IO 위의 AssetManager와 SVT 렌더 캐시.
namespace rocks::svt_runtime_test {

using namespace asset_test;

// 파괴 순서: 캐시 Shutdown → AssetManager Shutdown → 캐시 → AssetManager.
struct SvtRuntime {
    SvtRuntime() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), preparer(allocator), io(allocator),
          streamed(allocator), worker(allocator) {
        ready = RegisterTextureTypes(modules).IsOk() && names.Initialize().IsOk();
        FillManifestHeader(manifest);
    }

    ~SvtRuntime() noexcept {
        Close();
        CHECK(modules.Unregister());
    }

    // FixedId(id) 에셋의 쿠킹 패키지와 sidecar(없으면 빈 배열)를 매니페스트·IO에 더한다. Start 앞에
    // id 오름차순으로 부른다.
    bool AddCooked(uint64 id, Array<uint8>&& file, Array<uint8>&& streamedBytes) noexcept {
        auto added = manifest.entries.TryEmplaceBack(allocator);
        auto read = ReadPackage(allocator, file.View(), PackageReadOptions{});
        if (!added || !read || !FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        // 매니페스트의 프로필은 넣은 패키지들이 쿠킹된 프로필이다(모두 같아야 한다).
        manifest.profileSettings = read.Value().summary.profileSettings;
        manifest.cookerVersion = read.Value().summary.cookerVersion;

        if (!streamedBytes.IsEmpty()) {
            added.Value()->sidecarBytes = streamedBytes.Size();
            added.Value()->sidecarHash = ContentHasher::Hash(streamedBytes.View());
            StringBuilder<128> sidecarPath(allocator);
            if (!sidecarPath.TryAppend(rootDirectory) || !sidecarPath.TryAppendAscii('/') ||
                !AppendCookedSidecarPath(sidecarPath, FixedId(id), added.Value()->sidecarHash) ||
                !streamed.Add(sidecarPath.View(), streamedBytes.View()) ||
                !io.Add(sidecarPath.View(), streamed.files.Last().bytes.View())) {
                return false;
            }
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return LoaderPackagePath(path, rootDirectory, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file));
    }

    // 매니페스트를 검증하고 AssetManager·캐시를 시작한다. refreshable이면 준비자가 있는 원천
    // 모드다(새 판으로 바꿀 수 있다).
    bool Start(bool refreshable = false) noexcept {
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View()) ||
                !preparer.Save(manifest.entries[index])) {
                return false;
            }
        }

        constexpr uint64 ManagerContextHigh = 0x5356544d4752ull;
        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = rootDirectory;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &names;
        config.preparer = refreshable ? &preparer : nullptr;
        config.streamedIo = &streamed;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        if (!manager->Initialize()) {
            return false;
        }

        auto cacheMade =
            UniquePtr<SparseVolumeTextureRenderCache>::TryMake(allocator, allocator, *manager);
        if (!cacheMade) {
            return false;
        }

        cache = Move(cacheMade.Value());
        return true;
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // 범위 IO와 worker를 비울 때까지 내보낸다.
    void Drain() noexcept {
        for (uint32 round = 0;
             round < 64 && (!streamed.held.IsEmpty() || !worker.pending.IsEmpty()); ++round) {
            streamed.Complete();
            worker.RunAll();
        }
    }

    SparseVolumeTextureRenderInfo InfoOf(uint64 id) const noexcept {
        SparseVolumeTextureRenderInfo info;
        info.state = static_cast<SparseVolumeTextureRenderState>(0xff);
        (void)cache->Find(FixedId(id), info);
        return info;
    }

    void Close() noexcept {
        if (cache) {
            cache->Shutdown();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        cache.Reset();
        manager.Reset();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    StringView rootDirectory = "cooked";
    SavedEntriesPreparer preparer;
    TestPackageIo io;
    GateStreamedIo streamed;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    UniquePtr<SparseVolumeTextureRenderCache> cache;
    bool ready = false;
};

} // namespace rocks::svt_runtime_test
