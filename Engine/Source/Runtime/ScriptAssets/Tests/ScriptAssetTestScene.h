#pragma once

#include "../../AssetRuntime/Tests/LoaderTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/Package.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// Sparks 에셋 시험의 쿠킹 패키지 장면이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.111절 —
// ScriptAssets bridge 시험에서 옮겼다, 동작 같음).
namespace rocks::test::script_assets {

// 장면 패키지 파일 경로 버퍼 크기다.
constexpr usize ScenePathCapacity = 128;
// 장면 AssetManager Registry 문맥의 상위 값이다.
constexpr uint64 SceneRegistryContextHigh = 0x5343524153ull;

// 쿠킹 패키지 장면이다(InputActions InputAssetScene과 같은 방법 — ScriptAssets·ScriptGame 시험이
// 같이 쓴다): AssetEnv의 source Registry에
// 패키지를 만들어 쿠킹 byte로 쓰고, 메모리 io·매니페스트로 AssetManager를 띄운다.
class AssetScene {
public:
    explicit AssetScene(asset_test::AssetEnv& env) noexcept
        : manifest(env.allocator), io(env.allocator), worker(env.allocator), env_(env),
          packages_(env.allocator), ids_(env.allocator), files_(env.allocator),
          variants_(env.allocator) {
    }

    AssetScene(const AssetScene&) = delete;
    AssetScene& operator=(const AssetScene&) = delete;

    // id 패키지(쿠킹 종류)와 그 대표 에셋 T를 만든다.
    template <class T>
    bool AddAsset(uint64 id) noexcept {
        ObjectRegistry& source = *env_.source;
        auto made =
            NewPackage(source, source.OwnerAccess(), asset_test::FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset =
            asset_test::Make<T>(source, TypeIdOf<T>(), made.Value().Handle(), "");
        return !asset.IsNull() && packages_.TryPushBack(Move(made.Value())) && ids_.TryPushBack(id);
    }

    // Start가 매니페스트에 더할 언어별 판 짝이다(source 에셋의 culture 판이 variant — 둘 다
    // AddAsset으로 만든 id, Localization 6.5절 LZ5d2a).
    bool AddVariant(uint64 source, StringView culture, uint64 variant) noexcept {
        return variants_.TryPushBack(Variant{source, culture, variant}).IsOk();
    }

    // 만든 패키지를 쿠킹 byte로 써서 매니페스트·io에 넣고 AssetManager를 띄운다.
    bool Start() noexcept {
        ObjectRegistry& source = *env_.source;
        asset_test::FillManifestHeader(manifest);
        for (usize index = 0; index < packages_.Size(); ++index) {
            Array<uint8> file = asset_test::Write(env_.allocator, source, packages_[index].Handle(),
                                                  asset_test::CookedOptions());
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

        for (usize index = 0; index < files_.Size(); ++index) {
            StringBuilder<ScenePathCapacity> path(env_.allocator);
            if (!asset_test::LoaderPackagePath(path, Root, ids_[index],
                                               manifest.entries[index].packageHash) ||
                !io.Add(path.View(), files_[index].View())) {
                return false;
            }
        }

        for (const Variant& variant : variants_) {
            if (!asset_test::AddLocalizedVariant(manifest, variant.source, variant.culture,
                                                 variant.variant)) {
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
        config.registryContext = ContextId{SceneRegistryContextHigh, 1};
        config.registryOptions.names = &env_.names;
        auto made = UniquePtr<AssetManager>::TryMake(env_.allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // id 에셋의 상주 단위를 붙잡은 lease 수다(상주가 아니면 0). lease 소멸은 다음 Pump가 반영한다.
    uint32 Leases(uint64 id) noexcept {
        AssetManagerSnapshot snapshot(env_.allocator);
        if (!manager->Describe(snapshot)) {
            return NumericLimits<uint32>::Max();
        }

        for (const AssetManagerUnitInfo& info : snapshot.units) {
            for (uint32 index = 0; index < info.assetCount; ++index) {
                if (snapshot.unitAssets[info.firstAsset + index] == asset_test::FixedId(id)) {
                    return info.leases;
                }
            }
        }

        return 0;
    }

    // 살아 있는 티켓 수다.
    uint32 Tickets() noexcept {
        AssetManagerSnapshot snapshot(env_.allocator);
        return manager->Describe(snapshot) ? snapshot.liveTickets : NumericLimits<uint32>::Max();
    }

    static constexpr StringView Root = "cooked";

    CookedManifest manifest;
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    AssetManagerConfig config;

private:
    struct Variant {
        uint64 source = 0;
        StringView culture;
        uint64 variant = 0;
    };

    asset_test::AssetEnv& env_;
    Array<RootRef<Package>> packages_;
    Array<uint64> ids_;
    Array<Array<uint8>> files_;
    Array<Variant> variants_;

public:
    // 마지막 멤버라 가장 먼저 파괴된다(io·files_·매니페스트보다 먼저 — 로더가 그것을 본다).
    UniquePtr<AssetManager> manager;
};

} // namespace rocks::test::script_assets
