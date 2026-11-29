#include <Core/Math/Rotator.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 광원 Actor SkyLight다(Docs/Design/EngineRuntime 24.2.5절, D1).
namespace rocks {

Result<void> SkyLight::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // root는 Stationary SkyLightComponent다(UE ASkyLight — SkyLightComponent.cpp:1213).
    return context.With(&SkyLight::skyLightComponent, [](SkyLightComponent& light) noexcept {
        light.SetMobility(ComponentMobility::Stationary);
        return Result<void>::Success();
    });
}

} // namespace rocks
