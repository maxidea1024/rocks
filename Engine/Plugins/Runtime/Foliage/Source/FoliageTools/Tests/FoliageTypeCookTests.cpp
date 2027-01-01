// 식생 타입의 쿠킹 처리기 시험(Docs/Design/Foliage 8.3절): 어느 프로파일에서나 soft 의존을
// 따라가고, 추상 기반에 등록한 처리기를 파생 타입이 받는지.
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageType.generated.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <FoliageTools/Cook/FoliageTypeCook.h>
#include <Material/MaterialModule.h>
#include <Mesh/MeshBuildSettings.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_type_cook_tests_file {

TEST(FoliageTools_TypeCookFollowsSoftReferences) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    const FoliageTypeCookProcessor processor;
    const AssetIndexEntry entry(env.allocator);
    TargetProfile client(env.allocator);
    REQUIRE(client.graphicsBackends.TryEmplaceBack(env.allocator) &&
            client.graphicsBackends[0].TryAssign("D3D12"));
    const TargetProfile server(env.allocator);
    const PackageDependencyEntry soft{asset_test::FixedId(1), PackageDependencyKind::Soft, TypeId{},
                                      false};
    const PackageDependencyEntry hard{asset_test::FixedId(1), PackageDependencyKind::Hard, TypeId{},
                                      false};
    CHECK(processor.ClassifyCookDependency(entry, client, soft) == CookDependencyRule::Follow);
    CHECK(processor.ClassifyCookDependency(entry, server, soft) == CookDependencyRule::Follow);
    CHECK(processor.ClassifyCookDependency(entry, client, hard) == CookDependencyRule::Default);
}

TEST(FoliageTools_TypeCookServesDerivedTypes) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterMeshTypes(env.modules) && RegisterMaterialTypes(env.modules) &&
            RegisterFoliageTypes(env.modules));
    const FoliageTypeCookProcessor processor;
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    REQUIRE(table.Register(GeneratedType<FoliageType>::Id(), processor));
    const auto derived = table.Find(GeneratedType<FoliageTypeStaticMesh>::Id());
    CHECK(derived && derived.Value() == &processor);
    const auto other = table.Find(asset_test::TestAssetType());
    CHECK(other && other.Value() == &fallback);
}

} // namespace rocks::test::foliage_type_cook_tests_file
