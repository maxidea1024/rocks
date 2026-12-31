#include "../../../Runtime/GameFeatures/Tests/GameFeatureTestScene.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageReader.h>
#include <GameFeaturesCook/GameFeatureDataCook.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>

// 기능 데이터 쿠킹 처리기의 시험이다(Docs/Design/ModularGameplay 6.3절): 맞는 데이터의 쓰기, 데이터
// 문제의 진단(아무것도 쓰지 않음), 다른 타입의 대표 에셋, 등록과 정체성.
using namespace rocks;

namespace game_feature_data_cook_tests_file {

using asset_test::FixedId;
using game_feature_test::FeaturePackageId;
using game_feature_test::FeatureScene;

namespace {

// 데이터 장면을 쿠킹 문맥 하나로 쿠킹한다.
struct CookRig {
    explicit CookRig(FeatureScene& target) noexcept
        : scene(target), bulk(target.env.allocator), profile(target.env.allocator),
          entry(target.env.allocator), sink(target.env.allocator) {
        entry.id = FixedId(FeaturePackageId);
        ready = profile.id.TryAssign("Windows") && entry.path.TryAssign("/Fishing/Fishing");
    }

    Result<void> Cook(ObjectHandle package) noexcept {
        CookContext context;
        context.allocator = &scene.env.allocator;
        context.registry = scene.env.source.Get();
        context.access = scene.env.source->OwnerAccess();
        context.package = package;
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &sink;
        context.failure = &failure;
        return processor.Cook(context);
    }

    FeatureScene& scene;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    MemoryPackageSink sink;
    AssetDiagnostic failure;
    GameFeatureDataCookProcessor processor;
    bool ready = false;
};

} // namespace

// 맞는 데이터는 기본 쓰기 그대로다. 문제가 있으면 아무것도 쓰지 않고 진단을 남긴다.
TEST(GameFeatureDataCook_ChecksBeforeWriting) {
    FeatureScene scene;
    REQUIRE(scene.ready);
    auto* action = scene.AddAction("Action");
    REQUIRE(action != nullptr);
    {
        CookRig rig(scene);
        REQUIRE(rig.ready);
        REQUIRE(rig.Cook(scene.package.Handle()));
        CHECK(rig.sink.Bytes().Size() != 0 && rig.failure.code == AssetDiagnosticCode::None);
    }

    REQUIRE(action->problem.TryAssign("no weather is chosen"));
    CookRig rig(scene);
    REQUIRE(rig.ready);
    auto rejected = rig.Cook(scene.package.Handle());
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(rig.failure.code == AssetDiagnosticCode::InvalidGameFeatureData &&
          rig.failure.error == ErrorCode::InvalidArgument &&
          rig.failure.asset == FixedId(FeaturePackageId));
    CHECK(rig.sink.Bytes().Size() == 0);
}

// 대표 에셋이 다른 타입이거나 패키지가 비었으면 데이터의 문제가 아니라 그 오류다.
TEST(GameFeatureDataCook_WrongPackage) {
    FeatureScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    auto other = NewPackage(registry, registry.OwnerAccess(), FixedId(9), PackageKind::Editor);
    REQUIRE(other);
    CookRig rig(scene);
    REQUIRE(rig.ready);
    auto empty = rig.Cook(other.Value().Handle());
    CHECK(!empty && empty.Error() == ErrorCode::NotFound &&
          rig.failure.code == AssetDiagnosticCode::None);
    REQUIRE(!asset_test::Make<asset_test::TestAsset>(registry, asset_test::TestAssetType(),
                                                     other.Value().Handle(), "")
                 .IsNull());
    auto wrong = rig.Cook(other.Value().Handle());
    CHECK(!wrong && wrong.Error() == ErrorCode::TypeMismatch &&
          rig.failure.code == AssetDiagnosticCode::None);
}

// 등록하면 GameFeatureData가 이 처리기를 찾는다. 언어별 판은 받지 않는다.
TEST(GameFeatureDataCook_Register) {
    FeatureScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    CHECK(RegisterGameFeatureDataCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    GameFeatureDataCookProcessor processor;
    REQUIRE(RegisterGameFeatureDataCookProcessor(&processor, table));
    CHECK(RegisterGameFeatureDataCookProcessor(&processor, table).Error() ==
          ErrorCode::AlreadyExists);
    auto found = table.Find(TypeIdOf<GameFeatureData>());
    CHECK(found && found.Value() == &processor);
    CHECK(!processor.AcceptsLocalizedVariants());
}

} // namespace game_feature_data_cook_tests_file
