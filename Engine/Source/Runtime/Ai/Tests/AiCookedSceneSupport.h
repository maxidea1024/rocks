#pragma once

#include "../../AssetRuntime/Tests/LoaderTestSupport.h"
#include "../../AssetRuntime/Tests/SavedEntriesPreparer.h"

#include <Ai/AiSystem.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// AI 에셋 기본 로드 시험 공용 도우미다(Docs/Design/AiRuntime 2.11.2절·6.6절): 쿠킹 패키지를 메모리
// io·매니페스트로 띄운 AssetManager(AiCookedScene)와 ComponentAssetLoader·AiSystem을 가진 Game
// World 엔진(AiAssetWorld). 쿠킹 장면은 엔진보다 먼저 만들어 나중에 없앤다(엔진 종료가 lease를
// 놓는다).
namespace rocks::test {

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
ModuleLoader& ProcessModules() noexcept;

} // namespace rocks::test

namespace rocks::test::ai_cooked {

inline constexpr double FrameSeconds = 1.0 / 60.0;
inline constexpr usize PathCapacity = 128;
// Settle 반복 상한이다.
inline constexpr uint32 SettleRounds = 1000;

// 쿠킹 패키지들을 메모리 io·매니페스트로 띄운 AssetManager다(InputActions InputAssetScene과 같은
// 구성). Registry 이름 pool은 env 것이다 — 사본 key 이름이 그 pool의 Name이다.
class AiCookedScene {
public:
    AiCookedScene(asset_test::AssetEnv& env, uint64 contextHigh) noexcept
        : manifest(env.allocator), io(env.allocator), worker(env.allocator),
          preparer(env.allocator), env_(env), contextHigh_(contextHigh), packages_(env.allocator),
          ids_(env.allocator), bulks_(env.allocator), files_(env.allocator),
          primaries_(env.allocator), variants_(env.allocator) {
    }

    AiCookedScene(const AiCookedScene&) = delete;
    AiCookedScene& operator=(const AiCookedScene&) = delete;

    // 쿠킹 패키지를 넣는다. 넣는 차례는 상관없다(매니페스트의 순서인 id 오름차순으로 끼워 넣는다).
    // bulk 필드가 있는 에셋이면 bulk가 그 byte를 준다(Publish가 끝날 때까지 살아야 한다).
    bool Add(RootRef<Package> package, uint64 id, PackageBulkSource* bulk = nullptr) noexcept {
        usize at = ids_.Size();
        while (at > 0 && ids_[at - 1] > id) {
            --at;
        }

        return packages_.TryInsert(Move(package), at).IsOk() && ids_.TryInsert(id, at).IsOk() &&
               bulks_.TryInsert(bulk, at).IsOk();
    }

    // Add한 패키지 id를 PrimaryAsset으로 한다. bundle이 비지 않으면 그 이름의 bundle에 members(id
    // 오름차순)를 담는다. 에셋이 members를 가리켜야 한다. bundle과 members는 Publish가 끝날 때까지
    // 살아야 한다.
    bool MakePrimary(uint64 id, StringView bundle = {}, Span<const uint64> members = {}) noexcept {
        return primaries_.TryPushBack(Primary{id, bundle, members}).IsOk();
    }

    // Add한 패키지 variant를 source의 culture 판으로 한다. culture는 Publish가 끝날 때까지 살아야
    // 한다.
    bool MakeVariant(uint64 source, StringView culture, uint64 variant) noexcept {
        return variants_.TryPushBack(Variant{source, culture, variant}).IsOk();
    }

    // 패키지를 쿠킹 byte로 써서 매니페스트·io에 넣고 AssetManager를 띄운다.
    bool Publish() noexcept {
        ObjectRegistry& source = *env_.source;
        asset_test::FillManifestHeader(manifest);
        for (usize index = 0; index < packages_.Size(); ++index) {
            PackageWriteOptions options = asset_test::CookedOptions();
            options.bulkSource = bulks_[index];
            Array<uint8> file =
                asset_test::Write(env_.allocator, source, packages_[index].Handle(), options);
            if (file.IsEmpty()) {
                return false;
            }

            auto added = manifest.entries.TryEmplaceBack(env_.allocator);
            if (!added ||
                !asset_test::FillLoaderEntry(env_.allocator, *added.Value(), file, ids_[index]) ||
                !files_.TryPushBack(Move(file))) {
                return false;
            }
        }

        for (const Primary& primary : primaries_) {
            bool found = false;
            for (CookedManifestEntry& entry : manifest.entries) {
                if (entry.asset == asset_test::FixedId(primary.id)) {
                    found = true;
                    entry.flags |= static_cast<uint32>(CookedManifestFlags::PrimaryAsset);
                    if (!primary.bundle.IsEmpty() &&
                        !asset_test::AddBundle(entry, primary.bundle, primary.members)) {
                        return false;
                    }
                }
            }

            if (!found) {
                return false;
            }
        }

        for (const Variant& variant : variants_) {
            if (!asset_test::AddLocalizedVariant(manifest, variant.source, variant.culture,
                                                 variant.variant)) {
                return false;
            }
        }

        // io는 byte를 Span으로 본다 — files_가 다 찬 뒤에 넣는다.
        for (usize index = 0; index < files_.Size(); ++index) {
            if (!AddFile(*this, index)) {
                return false;
            }
        }

        if (!ValidateCookedManifest(manifest, env_.allocator)) {
            return false;
        }

        config.loader.allocator = &env_.allocator;
        config.loader.types = &env_.types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = Root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{contextHigh_, 1};
        config.registryOptions.names = env_.source->Names();
        config.preparer = refreshable ? &preparer : nullptr;
        auto made = UniquePtr<AssetManager>::TryMake(env_.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // 에셋 id를 version(Publish한 다른 장면)의 내용으로 다시 저장한다. refreshable이어야 한다.
    // version은 이 장면보다 오래 살아야 한다(byte를 빌린다).
    bool Save(const AiCookedScene& version, uint64 id) noexcept {
        for (usize index = 0; index < version.ids_.Size(); ++index) {
            if (version.ids_[index] == id) {
                const AssetId asset = asset_test::FixedId(id);
                return refreshable && AddFile(version, index) &&
                       manager->RefreshAssets(Span<const AssetId>(&asset, 1)).IsOk() &&
                       manager->Pump().IsOk();
            }
        }

        return false;
    }

    // 로더 IO·worker를 내보내며 Pump를 준비 중인 티켓과 로더 단위가 없어질 때까지 되풀이한다(횟수
    // 상한).
    bool Settle() noexcept {
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(env_.allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.preparingTickets == 0 && snapshot.loader.units.IsEmpty() &&
                io.held.IsEmpty() && worker.pending.IsEmpty() && io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // 다 읽은 뒤 원본 패키지를 놓는다. env의 Registry를 먼저 끝내는 시험이 Publish 뒤에 부른다.
    void ReleasePackages() noexcept {
        packages_.Clear();
    }

    static constexpr StringView Root = "cooked";

    CookedManifest manifest;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    asset_test::SavedEntriesPreparer preparer;
    AssetManagerConfig config;
    // 참이면 Save로 에셋을 다시 저장할 수 있다. Publish 전에 정한다.
    bool refreshable = false;

private:
    // from이 쿠킹한 index번 파일을 IO에, 그 항목을 준비자에 넣는다.
    bool AddFile(const AiCookedScene& from, usize index) noexcept {
        const CookedManifestEntry& entry = from.manifest.entries[index];
        StringBuilder<PathCapacity> path(env_.allocator);
        return asset_test::LoaderPackagePath(path, Root, from.ids_[index], entry.packageHash) &&
               io.Add(path.View(), from.files_[index].View()) && preparer.Save(entry);
    }

    struct Primary {
        uint64 id = 0;
        StringView bundle{};
        Span<const uint64> members{};
    };

    struct Variant {
        uint64 source = 0;
        StringView culture{};
        uint64 variant = 0;
    };

    asset_test::AssetEnv& env_;
    uint64 contextHigh_ = 0;
    Array<RootRef<Package>> packages_;
    Array<uint64> ids_;
    Array<PackageBulkSource*> bulks_;
    Array<Array<uint8>> files_;
    Array<Primary> primaries_;
    Array<Variant> variants_;

public:
    // 마지막 멤버라 가장 먼저 파괴된다(io·files_·매니페스트보다 먼저 — 로더가 그것을 본다).
    UniquePtr<AssetManager> manager;
};

// ComponentAssetLoader와 AiSystem을 가진 Game World의 엔진이다. Start가 loader를 장면 manager에
// 묶는다.
//
// engineMemory가 있으면 엔진이 그것으로 할당한다(엔진 Subsystem이 만든 데이터가 엔진보다 오래 사는
// 에셋에 남는 시험 — 예: 준비한 사운드).
struct AiAssetWorld {
    explicit AiAssetWorld(Allocator* engineMemory = nullptr) noexcept
        : engineAllocator(engineMemory != nullptr ? *engineMemory : allocator) {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "Field";
        subsystems[0] = ComponentAssetLoader::Type();
        subsystems[1] = AiSystem::Type();
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 2);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
    }

    Result<void> Start(AssetManager& manager) noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, engineAllocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto initialized = engine->Initialize(config); !initialized) {
            return initialized;
        }

        ComponentAssetLoader* loader = Loader();
        if (loader == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return loader->BindManager(manager);
    }

    ~AiAssetWorld() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    ComponentAssetLoader* Loader() noexcept {
        return Current().GetSubsystem<ComponentAssetLoader>();
    }

    bool Playing(ObjectHandle actor) noexcept {
        auto state = Current().GetActorState(actor);
        return state && state.Value() == ActorState::Playing;
    }

    SystemAllocator allocator;
    Allocator& engineAllocator;
    WorldSubsystemType subsystems[2];
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

} // namespace rocks::test::ai_cooked
