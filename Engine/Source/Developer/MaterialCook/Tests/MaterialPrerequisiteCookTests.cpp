#include "MaterialVariantSceneTestSupport.h"

#include <Base/Compiler.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>

// 아직 효과가 없는 속성의 쿠킹 진단 시험이다(Docs/Design/MaterialSystem 12.8절 개정 208).
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA

namespace {

constexpr uint64 PrerequisiteCode =
    static_cast<uint64>(material::MaterialDiagnosticCode::PrerequisiteMissing);
constexpr uint64 PolyteMaterialIdValue = 0x9e8;

material::MaterialAssetReference PolyteMaterial() noexcept {
    material::MaterialAssetReference reference;
    reference.assetId = asset_test::FixedId(PolyteMaterialIdValue);
    return reference;
}

bool FailedOnPrerequisite(const CookOut& out, uint64 id) noexcept {
    return out.failure.code == AssetDiagnosticCode::MaterialTranslationFailed &&
           out.failure.error == ErrorCode::InvalidArgument &&
           out.failure.detail == PrerequisiteCode &&
           out.failure.related == asset_test::FixedId(id) && out.warnings.IsEmpty() &&
           out.sink.Bytes().IsEmpty();
}

bool WarnedOnce(const CookOut& out, uint64 id) noexcept {
    return out.warnings.Size() == 1 &&
           out.warnings[0].code == AssetDiagnosticCode::MaterialTranslationWarning &&
           out.warnings[0].warning && out.warnings[0].related == asset_test::FixedId(id) &&
           out.warnings[0].setting == PrerequisiteCode;
}

} // namespace

// 머티리얼의 속성에 값이 있으면 쿠킹은 실패하고, 값을 지우면 다시 된다. 편집기의 다시 만들기는
// 경고만 하고 묶음을 준다.
TEST(MaterialCook_PrerequisitePropertyFailsCook) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const auto assign = [&](const material::MaterialAssetReference& value) noexcept {
        return asset_test::WithBorrow<Material>(*scene.env.source, scene.material,
                                                [&](Material& material) noexcept {
                                                    material.virtualizedGeometryOverride = value;
                                                    return true;
                                                });
    };

    REQUIRE(assign(PolyteMaterial()));
    CookOut failed(scene.env.allocator);
    CHECK(!scene.Cook(failed));
    CHECK(FailedOnPrerequisite(failed, MaterialIdValue));

    MaterialCookProcessor processor(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    CookOut rebuilt(scene.env.allocator);
    CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, rebuilt);
    MaterialShaderBundleRecord record(scene.env.allocator);
    REQUIRE(processor.BuildBundles(context, record));
    CHECK(!record.sets.IsEmpty());
    CHECK(WarnedOnce(rebuilt, MaterialIdValue));

    REQUIRE(assign(material::MaterialAssetReference{}));
    CookOut cleared(scene.env.allocator);
    REQUIRE(scene.Cook(cleared));
    CHECK(cleared.warnings.IsEmpty());
}

// 인스턴스는 변형이 아니어도 검사한다. 속성은 실패이고 파라미터 override는 경고다.
TEST(MaterialCook_PrerequisiteOnInstances) {
    VariantScene variants;
    REQUIRE(variants.ready);
    constexpr int32 NoFlag = -1;
    constexpr usize PropertySlot = 0;
    constexpr usize OverrideSlot = 1;
    constexpr usize VariantSlot = 2;
    const auto setProperty = [](ObjectRegistry&, MaterialInstance& value) noexcept {
        value.virtualizedGeometryOverride = PolyteMaterial();
        return true;
    };
    REQUIRE(variants.Setup(PropertySlot, variants.scene.material, NoFlag, setProperty));
    REQUIRE(variants.Setup(VariantSlot, variants.scene.material, 1, setProperty));
    REQUIRE(variants.Setup(OverrideSlot, variants.scene.material, NoFlag,
                           [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                               return value.fontOverrides
                                   .TryPushBack(
                                       material::FontParameterOverride(registry.ObjectAllocator()))
                                   .IsOk();
                           }));

    const usize failing[] = {PropertySlot, VariantSlot};
    for (const usize slot : failing) {
        CookOut out(variants.scene.env.allocator);
        CHECK(!variants.Cook(slot, out));
        CHECK(FailedOnPrerequisite(out, VariantScene::FirstIdValue + slot));
    }

    CookOut warned(variants.scene.env.allocator);
    REQUIRE(variants.Cook(OverrideSlot, warned));
    CHECK(WarnedOnce(warned, VariantScene::FirstIdValue + OverrideSlot));
}

#endif

} // namespace rocks::material_cook_test
