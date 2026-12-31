#include <AssetTestFixtures/DeclaredSubobjectAssets.generated.h>
#include <AssetTestFixtures/DeclaredSubobjectAssets.h>
#include <Object/SubobjectDefaultsContext.h>

// 선언된 하위 객체에 소유 클래스가 주는 기본값이다(Docs/Design/AssetSystem 5.8절 시험).
namespace rocks::asset_fixture {

namespace {

constexpr int32 BodyLevel = 11;
constexpr int32 ArmLevel = 22;

} // namespace

Result<void> DeclaredAsset::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto set = context.With(&DeclaredAsset::body,
                                [](DeclaredPart& part) noexcept {
                                    part.level = BodyLevel;
                                    return Result<void>::Success();
                                });
        !set) {
        return set;
    }

    if (auto set = context.With(&DeclaredAsset::arm,
                                [](DeclaredPart& part) noexcept {
                                    part.level = ArmLevel;
                                    return Result<void>::Success();
                                });
        !set) {
        return set;
    }

    return context.With(&DeclaredAsset::target, [](TestSoftDefaultPart& part) noexcept {
        return part.target.TryAssign(DeclaredSoftTarget, StringView());
    });
}

} // namespace rocks::asset_fixture
