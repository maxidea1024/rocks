#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/LightBake/LightBakePortal.generated.h>
#include <World/LightBake/LightBakePortal.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/SceneComponent.generated.h>

// 굽기 portal Actor(Docs/Design/Ignis 14.8.2절).
namespace rocks {

Result<void> LightBakePortal::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE ULightmassPortalComponent 생성자의 축척(PortalComponent.cpp:20)이다. 축척을 먼저 두고
    // Static으로 바꾼다.
    return context.With(&LightBakePortal::portal, [](LightBakePortalComponent& value) noexcept {
        if (auto scale = value.SetRelativeScale(DefaultPortalScale); !scale) {
            return scale;
        }

        value.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

} // namespace rocks
