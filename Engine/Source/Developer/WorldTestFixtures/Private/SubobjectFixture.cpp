#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <Object/SubobjectDefaultsContext.h>

// World 선언 subobject fixture의 기본값 덮기다(Docs/Design/Prefab 10.2절).
namespace rocks::world_fixture {

Result<void> SubobjectActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&SubobjectActor::part, [](SubobjectSceneComponent& value) noexcept {
        value.setting = DefaultPartSetting;
        return Result<void>::Success();
    });
}

Result<void>
SubobjectStaticPartActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&SubobjectStaticPartActor::part,
                        [](SubobjectSceneComponent& value) noexcept {
                            value.SetMobility(ComponentMobility::Static);
                            return Result<void>::Success();
                        });
}

} // namespace rocks::world_fixture
