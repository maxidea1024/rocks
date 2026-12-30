#include <Core/Math/Rotator.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/Light.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/RectLight.generated.h>
#include <World/Lights/RectLight.h>
#include <World/Lights/RectLightComponent.generated.h>
#include <World/Lights/RectLightComponent.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 광원 Actor RectLight다(Docs/Design/EngineRuntime 24.2.5절, D1).
namespace rocks {

Result<void> RectLight::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // root는 Stationary RectLightComponent다(UE ARectLight — RectLight.cpp:12).
    return context.With(&RectLight::rectLightComponent, [](RectLightComponent& light) noexcept {
        light.SetMobility(ComponentMobility::Stationary);
        return Result<void>::Success();
    });
}

} // namespace rocks
