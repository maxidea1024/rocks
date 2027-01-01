#include <Object/SubobjectDefaultsContext.h>
#include <ReflectionTestFixtures/SubobjectSoftFixture.generated.h>
#include <ReflectionTestFixtures/SubobjectSoftFixture.h>

namespace rocks::reflection_fixture {

Result<void> SubobjectSoftOwner::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto set = context.With(&SubobjectSoftOwner::moved,
                                [](SubobjectSoftPart& part) noexcept {
                                    return part.target.TryAssign(AssetId{Guid{0x5DEF, 0x12}},
                                                                 StringView());
                                });
        !set) {
        return set;
    }

    return context.With(&SubobjectSoftOwner::cleared, [](SubobjectSoftPart& part) noexcept {
        return part.target.TryAssign(AssetId{}, StringView());
    });
}

} // namespace rocks::reflection_fixture
