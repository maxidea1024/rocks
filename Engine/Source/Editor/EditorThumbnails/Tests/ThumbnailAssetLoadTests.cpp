#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "../Private/CurveThumbnail.h"
#include "../Private/EditorThumbnailsRegistration.h"
#include "../Private/ThumbnailAssetLoad.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/VectorCurveAsset.generated.h>
#include <CurveAssets/VectorCurveAsset.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>

// 썸네일 일감의 에셋 로드와 이 모듈의 등록을 시험한다(Docs/Design/RocksStrata 52.6절).
namespace thumbnail_asset_load_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using editor::EditorThumbnailsRegistration;
using editor::MakeCurveThumbnail;
using editor::ShellExtensions;
using editor::ThumbnailAssetLoad;

TEST(ThumbnailAssetLoad_KeepsAssetWhileAlive) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    REQUIRE(rig.Cook() && rig.Start());
    {
        ThumbnailAssetLoad load;
        CHECK(load.IsLoaded().Error() == ErrorCode::NotReady);
        REQUIRE(load.Start(env.allocator, *rig.manager, FixedId(1), TestAssetType()));
        CHECK(load.Start(env.allocator, *rig.manager, FixedId(1), TestAssetType()).Error() ==
              ErrorCode::AlreadyExists);
        auto waiting = load.IsLoaded();
        REQUIRE(waiting);
        CHECK(!waiting.Value());

        REQUIRE(rig.Settle());
        auto loaded = load.IsLoaded();
        REQUIRE(loaded);
        CHECK(loaded.Value());
        CHECK(load.Lease().Asset() == FixedId(1));
    }

    REQUIRE(rig.Settle());
    CHECK(rig.UnitCount() == 0);
}

// 로드가 끝나기 전에 부숴도 늦은 알림이 안전하다. 없는 에셋과 다른 타입은 오류다.
TEST(ThumbnailAssetLoad_DropsAndFails) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ManagerRig rig(env);
    rig.scene.Add(1);
    REQUIRE(rig.Cook() && rig.Start());
    {
        ThumbnailAssetLoad dropped;
        REQUIRE(dropped.Start(env.allocator, *rig.manager, FixedId(1), TestAssetType()));
    }

    REQUIRE(rig.Settle());
    CHECK(rig.UnitCount() == 0);

    ThumbnailAssetLoad missing;
    CHECK(missing.Start(env.allocator, *rig.manager, FixedId(2), TestAssetType()).Error() ==
          ErrorCode::NotFound);
    CHECK(missing.IsLoaded().Error() == ErrorCode::NotReady);

    ThumbnailAssetLoad mistyped;
    const TypeId curve = ObjectTypeIdOf<FloatCurveAsset>();
    if (mistyped.Start(env.allocator, *rig.manager, FixedId(1), curve)) {
        REQUIRE(rig.Settle());
        CHECK(!mistyped.IsLoaded());
    }
}

TEST(EditorThumbnails_RegistersCurves) {
    SystemAllocator allocator;
    ShellExtensions extensions(allocator);
    EditorThumbnailsRegistration registration;
    const TypeId types[] = {ObjectTypeIdOf<FloatCurveAsset>(), ObjectTypeIdOf<VectorCurveAsset>(),
                            ObjectTypeIdOf<ColorCurveAsset>()};
    REQUIRE(registration.Register(extensions, {}));
    for (const TypeId type : types) {
        const auto* thumbnail = extensions.FindAssetThumbnail(type);
        REQUIRE(thumbnail != nullptr);
        CHECK(thumbnail->version == editor::CurveThumbnailVersion);
    }

    CHECK(registration.Register(extensions, {}).Error() == ErrorCode::AlreadyExists);
    EditorThumbnailsRegistration other;
    CHECK(other.Register(extensions, {}).Error() == ErrorCode::AlreadyExists);
    registration.Release();
    for (const TypeId type : types) {
        CHECK(extensions.FindAssetThumbnail(type) == nullptr);
    }

    REQUIRE(other.Register(extensions, {}));
    other.Release();

    // 에셋을 로드할 곳이 없으면 만들지 못한다.
    CHECK(MakeCurveThumbnail({.allocator = allocator, .asset = FixedId(1), .type = types[0]})
              .Error() == ErrorCode::NotReady);
}

} // namespace thumbnail_asset_load_tests_file
