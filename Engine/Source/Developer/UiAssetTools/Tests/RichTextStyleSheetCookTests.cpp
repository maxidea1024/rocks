#include <AssetCooker/CookTargets.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <TestSupport/Test.h>
#include <UiAssetTools/RichTextStyleSheetCook.h>
#include <UiAssetTools/WidgetAssetCook.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>

// 스타일 시트 쿠킹 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md 53.9.2절
// 7항): 시트 처리기의 항목 검사, 위젯 에셋의 Soft 의존을 늘 따라가는 판정.
using namespace rocks;
namespace rich_text_style_sheet_cook_tests_file {

using namespace rocks::ui;

namespace {

constexpr uint64 SheetCookId = 0x554a;
constexpr uint64 SheetCookTarget = 0x554b;

} // namespace

// 잘못된 항목(빈 이름)이 있는 시트는 RUI1022로 거절하고, 고친 시트는 쿠킹 패키지를 쓴다.
TEST(UiAssetTools_StyleSheetCookRejectsInvalidStyles) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWidgetTypes(env.modules));
    ObjectRegistry& registry = *env.source;
    const auto access = registry.OwnerAccess();
    ObjectAccessScope scope(access);
    auto made = NewPackage(registry, access, asset_test::FixedId(SheetCookId), PackageKind::Editor);
    REQUIRE(made);
    const ObjectHandle package = made.Value().Handle();
    const ObjectHandle asset =
        asset_test::Make<Asset>(registry, TypeIdOf<RichTextStyleSheet>(), package, "");
    REQUIRE(!asset.IsNull());
    {
        auto sheet = registry.ResolveForWrite<RichTextStyleSheet>(access, asset);
        REQUIRE(sheet);
        REQUIRE(sheet.Value().Get().Value()->styles.TryEmplaceBack(env.allocator));
    }

    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    AssetIndexEntry entry(env.allocator);
    entry.id = asset_test::FixedId(SheetCookId);
    REQUIRE(entry.path.TryAssign("/Game/Ui/T_Cook"));
    MemoryBulkSource bulk(env.allocator);
    const RichTextStyleSheetCookProcessor processor;
    const auto cook = [&](MemoryPackageSink& sink, AssetDiagnostic& failure) noexcept {
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &registry;
        context.access = access;
        context.package = package;
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &sink;
        context.failure = &failure;
        return processor.Cook(context);
    };

    {
        MemoryPackageSink sink(env.allocator);
        AssetDiagnostic failure;
        auto cooked = cook(sink, failure);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::InvalidWidgetAsset);
        CHECK(failure.detail ==
              static_cast<uint64>(WidgetCompileDiagnosticCode::TextStyleSheetInvalid));
        CHECK(failure.asset == entry.id);
        CHECK(sink.Bytes().IsEmpty());
    }

    {
        auto sheet = registry.ResolveForWrite<RichTextStyleSheet>(access, asset);
        REQUIRE(sheet);
        REQUIRE(sheet.Value().Get().Value()->styles[0].name.TryAssign("title"));
    }

    MemoryPackageSink sink(env.allocator);
    AssetDiagnostic failure;
    CHECK(cook(sink, failure));
    CHECK(!sink.Bytes().IsEmpty());

    DefaultCookProcessor fallback;
    CookProcessorTable processors(env.allocator, env.types, fallback);
    RichTextStyleSheetCookProcessor registered;
    REQUIRE(RegisterRichTextStyleSheetCookProcessor(&registered, processors));
    auto found = processors.Find(TypeIdOf<RichTextStyleSheet>());
    REQUIRE(found);
    CHECK(found.Value() == &registered);
    CHECK(RegisterRichTextStyleSheetCookProcessor(nullptr, processors).Error() ==
          ErrorCode::InvalidArgument);
}

// 위젯 에셋의 Soft 의존(시트·목록 엔트리·이미지)은 cookSoftReferences가 꺼져도 따라간다. 도구 전용
// 의존은 따라가지 않는다.
TEST(UiAssetTools_WidgetAssetCookFollowsSoftDependencies) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready());
    const WidgetAssetCookProcessor processor;
    const TargetProfile profile(env.allocator);
    const AssetIndexEntry entry(env.allocator);
    const auto follows = [&](const CookProcessor* classifier, PackageDependencyKind kind) noexcept {
        return CookDependencyFollowed(classifier, &profile, entry,
                                      {asset_test::FixedId(SheetCookTarget), kind},
                                      false) == CookDependencyReach::Target;
    };
    CHECK(follows(&processor, PackageDependencyKind::Soft));
    CHECK(!follows(nullptr, PackageDependencyKind::Soft));
    CHECK(follows(&processor, PackageDependencyKind::Hard));
    CHECK(!follows(&processor, PackageDependencyKind::EditorOnly));
    CHECK(!follows(&processor, PackageDependencyKind::Build));
}

} // namespace rich_text_style_sheet_cook_tests_file
