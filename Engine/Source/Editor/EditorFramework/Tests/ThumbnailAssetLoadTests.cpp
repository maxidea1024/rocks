#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <EditorFramework/Thumbnails/ThumbnailAssetLoad.h>
#include <TestSupport/Test.h>

// 썸네일 일감의 에셋 로드를 시험한다(Docs/Design/RocksStrata 52.6절).
namespace thumbnail_asset_load_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using editor::ThumbnailAssetLoad;

namespace {

// 시험 에셋의 타입이 아닌 것이다.
constexpr TypeId OtherType{0x54484d4241534c44, 1};

} // namespace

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
    if (mistyped.Start(env.allocator, *rig.manager, FixedId(1), OtherType)) {
        REQUIRE(rig.Settle());
        CHECK(!mistyped.IsLoaded());
    }
}

} // namespace thumbnail_asset_load_tests_file
