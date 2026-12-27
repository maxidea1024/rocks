#include "AssetTestSupport.h"

#include <AssetRuntime/PerPlatformFloat.generated.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <AssetTestFixtures/BundleAssets.generated.h>
#include <AssetTestFixtures/BundleAssets.h>

// 쿠킹 패키지 쓰기가 플랫폼별 값을 대상 프로파일의 값으로 푸는지 본다(Docs/Design/VirtualTexture
// 5.4절 2). 값은 InstancedStruct 안에 둔다(어느 자리든 같은 hook을 지난다). 레벨·프리팹 본문은
// PrefabEditor의 PrefabSubsystemTests.cpp가 본다.
using namespace rocks;
namespace package_platform_value_tests_file {

using namespace rocks::asset_test;
using asset_fixture::BundleAsset;

namespace {

constexpr uint64 PlatformPackageId = 931;
constexpr float PlatformDefault = 1.0f;
constexpr float PlatformWindows = 0.5f;

// extra에 PerPlatformFloat{기본 1, Windows 0.5}를 둔 에셋 패키지다.
struct PlatformValueScene {
    explicit PlatformValueScene(AssetEnv& env) noexcept {
        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(PlatformPackageId),
                               PackageKind::Editor);
        auto windows = env.names.TryIntern("Windows");
        if (!made || !windows) {
            return;
        }

        package = Move(made.Value());
        asset = Make<BundleAsset>(registry, GeneratedType<BundleAsset>::Id(), package.Handle(), "");
        ready =
            !asset.IsNull() &&
            WithBorrow<BundleAsset>(registry, asset, [&](BundleAsset& value) noexcept {
                if (!value.extra.Emplace<PerPlatformFloat>(env.types, registry.ObjectAllocator())) {
                    return false;
                }

                PerPlatformFloat& scale = *value.extra.Get<PerPlatformFloat>();
                scale.defaultValue = PlatformDefault;
                return scale.perPlatform.Insert(windows.Value(), PlatformWindows).IsOk();
            });
    }

    RootRef<Package> package;
    ObjectHandle asset{};
    bool ready = false;
};

// options로 쓴 패키지를 target에 읽은 기본값이다(실패하면 -1). overrides에 덮어쓴 값의 수를 둔다.
float ReadBack(AssetEnv& env, const PlatformValueScene& scene, const PackageWriteOptions& options,
               usize& overrides) noexcept {
    Array<uint8> files[1] = {Write(env.allocator, *env.source, scene.package.Handle(), options)};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    if (files[0].IsEmpty() ||
        !LoadAll(env, *env.target, files, options.kind, nullptr, roots, handles)) {
        return -1.0f;
    }

    auto loaded = env.target->FindChild(env.target->OwnerAccess(), handles[0], "");
    const BundleAsset* value = loaded ? Pointer<BundleAsset>(*env.target, loaded.Value()) : nullptr;
    const PerPlatformFloat* scale =
        value != nullptr ? value->extra.Get<PerPlatformFloat>() : nullptr;
    if (scale == nullptr) {
        return -1.0f;
    }

    overrides = scale->perPlatform.Count();
    return scale->defaultValue;
}

} // namespace

TEST(AssetPackage_CookedWriteResolvesPlatformValues) {
    {
        AssetEnv env;
        REQUIRE(env.Ready());
        PlatformValueScene scene(env);
        REQUIRE(scene.ready);
        usize overrides = 0;
        CHECK(ReadBack(env, scene, CookedOptions(), overrides) == PlatformWindows);
        CHECK(overrides == 0);
        // 쓰는 동안 객체의 값은 바뀌지 않는다.
        const BundleAsset* value = Pointer<BundleAsset>(*env.source, scene.asset);
        REQUIRE(value != nullptr);
        const PerPlatformFloat* scale = value->extra.Get<PerPlatformFloat>();
        REQUIRE(scale != nullptr);
        CHECK(scale->defaultValue == PlatformDefault && scale->perPlatform.Count() == 1);
    }

    {
        // 덮어쓴 값이 없는 프로파일은 기본값이다.
        AssetEnv env;
        REQUIRE(env.Ready());
        PlatformValueScene scene(env);
        REQUIRE(scene.ready);
        PackageWriteOptions options = CookedOptions();
        options.profileId = "Linux";
        usize overrides = 0;
        CHECK(ReadBack(env, scene, options, overrides) == PlatformDefault);
        CHECK(overrides == 0);
    }

    // 에디터 패키지는 덮어쓴 값까지 그대로 담는다.
    AssetEnv env;
    REQUIRE(env.Ready());
    PlatformValueScene scene(env);
    REQUIRE(scene.ready);
    usize overrides = 0;
    CHECK(ReadBack(env, scene, EditorOptions(), overrides) == PlatformDefault);
    CHECK(overrides == 1);
}

} // namespace package_platform_value_tests_file
