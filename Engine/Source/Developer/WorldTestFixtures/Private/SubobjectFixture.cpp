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

Result<void> SubobjectSwapActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    if (auto part = context.With<SubobjectFancySceneComponent>(
            &SubobjectSwapActor::part,
            [](SubobjectFancySceneComponent& value) noexcept {
                value.setting *= SettingScale;
                value.shine = DefaultShine;
                return Result<void>::Success();
            });
        !part) {
        return part;
    }

    return context.With<SubobjectFancySceneComponent>(
        &SubobjectSwapActor::root, [](SubobjectFancySceneComponent& value) noexcept {
            value.shine = DefaultShine;
            return Result<void>::Success();
        });
}

Result<void>
SubobjectUnswappedActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With<SubobjectFancySceneComponent>(
        &SubobjectUnswappedActor::part, [](SubobjectFancySceneComponent& value) noexcept {
            value.shine = SubobjectSwapActor::DefaultShine;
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
