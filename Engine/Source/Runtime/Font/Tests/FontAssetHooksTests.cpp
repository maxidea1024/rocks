#include "FontAssetScene.h"

#include <AssetRuntime/AssetTypeHooks.h>
#include <Font/FontAssetHooks.h>
#include <TestSupport/Test.h>

// 글꼴의 타입 hook 시험이다(Docs/Design/MaterialSystem 6.15절 9항): 미리 구운 페이지 텍스처를 Build
// 의존으로 낸다. 같은 페이지는 한 번이고 텍스처가 빈 칸은 건너뛴다. 두 번 등록하면 AlreadyExists다.
namespace rocks::font_test {

TEST(Font_PagesAreBuildDependencies) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    constexpr uint64 SecondPagePackage = 0x0f04;
    RootRef<Object> secondRoot;
    ObjectHandle second;
    REQUIRE(
        scene.AddPackage(SecondPagePackage, GeneratedType<Texture2D>::Id(), secondRoot, second));
    SystemAllocator allocator;
    AssetTypeHookTable table(allocator, scene.env.types);
    Array<AssetTypeHookRegistration> registrations(allocator);
    REQUIRE(RegisterFontAssetHooks(table, registrations));
    CHECK(registrations.Size() == 1);
    CHECK(RegisterFontAssetHooks(table, registrations).Error() == ErrorCode::AlreadyExists);

    const auto collect = [&](AssetDependencySink& sink) noexcept {
        return table
            .CollectBuildDependencies(scene.Registry(), scene.Registry().OwnerAccess(), scene.font,
                                      GeneratedType<Font>::Id(),
                                      asset_test::FixedId(FontAssetScene::FontPackage), sink)
            .IsOk();
    };
    AssetDependencySink empty(allocator);
    REQUIRE(collect(empty));
    CHECK(empty.Dependencies().IsEmpty());

    scene.EditFont().cacheType = FontCacheType::Prebaked;
    scene.AddPage(scene.page);
    scene.AddPage(ObjectHandle{});
    scene.AddPage(second);
    scene.AddPage(scene.page);
    REQUIRE(scene.ready);
    AssetDependencySink sink(allocator);
    REQUIRE(collect(sink));
    REQUIRE(sink.Dependencies().Size() == 2);
    bool found[2] = {};
    for (const PackageDependencyEntry& entry : sink.Dependencies()) {
        CHECK(entry.kind == PackageDependencyKind::Build);
        found[0] = found[0] || entry.asset == asset_test::FixedId(FontAssetScene::PagePackage);
        found[1] = found[1] || entry.asset == asset_test::FixedId(SecondPagePackage);
    }

    CHECK(found[0] && found[1]);
    registrations.Clear();
}

} // namespace rocks::font_test
