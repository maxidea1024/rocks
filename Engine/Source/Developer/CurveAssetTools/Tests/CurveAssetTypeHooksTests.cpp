#include <AssetRuntime/AssetBoundsDataExtension.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <CurveAssets/CurveAssetsModule.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/FloatCurveBoundsData.h>
#include <CurveAssetTools/CurveAssetTypeHooks.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 커브 에셋의 타입 hook 시험이다(Docs/Design/WorldStreaming 2.5.1절).
using namespace rocks;
namespace curve_asset_type_hooks_tests_file {

namespace {

constexpr usize MaxFailedAllocations = 64;
constexpr uint64 CurveId = 81;

struct HookScene {
    HookScene() noexcept : table(env.allocator, env.types), tokens(env.allocator) {
        if (!env.Ready() || !RegisterCurveAssetsTypes(env.modules)) {
            return;
        }

        ObjectRegistry& registry = *env.source;
        auto package = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(CurveId),
                                  PackageKind::Editor);
        if (!package) {
            return;
        }

        curve = asset_test::Make<FloatCurveAsset>(registry, GeneratedType<FloatCurveAsset>::Id(),
                                                  package.Value().Handle(), "");
        ready =
            asset_test::WithBorrow<FloatCurveAsset>(
                registry, curve,
                [](FloatCurveAsset& value) noexcept {
                    value.curve.postExtrapolation = CurveExtrapolation::Linear;
                    return value.curve.TryAddKey(0.0f, 1.0f) && value.curve.TryAddKey(10.0f, 5.0f);
                }) &&
            RegisterCurveAssetTypeHooks(table, tokens).IsOk();
    }

    Result<SharedPtr<const AssetBoundsData>> Read(Allocator& allocator) noexcept {
        const auto* const hook = static_cast<const AssetBoundsDataHook*>(
            table.FindExtension(GeneratedType<FloatCurveAsset>::Id(), AssetBoundsDataExtension));
        if (hook == nullptr) {
            return Result<SharedPtr<const AssetBoundsData>>::Failure(ErrorCode::NotFound);
        }

        return hook->read(allocator, *env.source, env.source->OwnerAccess(), curve);
    }

    asset_test::AssetEnv env;
    ObjectHandle curve;
    AssetTypeHookTable table;
    Array<AssetTypeHookRegistration> tokens;
    bool ready = false;
};

} // namespace

TEST(CurveAssetTypeHooks_CopyTheCurve) {
    HookScene scene;
    REQUIRE(scene.ready);
    auto read = scene.Read(scene.env.allocator);
    REQUIRE(read && read.Value());
    const TangentCurve& curve = static_cast<const FloatCurveBoundsData&>(*read.Value()).curve;
    CHECK(curve.KeyCount() == 2 && curve.Evaluate(10.0f) == 5.0f);
    CHECK(curve.postExtrapolation == CurveExtrapolation::Linear);
}

TEST(CurveAssetTypeHooks_RegisterOnce) {
    HookScene scene;
    REQUIRE(scene.ready);
    const usize count = scene.tokens.Size();
    CHECK(RegisterCurveAssetTypeHooks(scene.table, scene.tokens).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.tokens.Size() == count);
}

TEST(CurveAssetTypeHooks_OutOfMemory) {
    HookScene scene;
    REQUIRE(scene.ready);
    test::NFailAllocator failing(scene.env.allocator);
    bool finished = false;
    for (usize attempt = 1; attempt <= MaxFailedAllocations && !finished; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto read = scene.Read(failing);
        finished = read.IsOk();
        CHECK(finished ? attempt > 1 : read.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished);
}

} // namespace curve_asset_type_hooks_tests_file
