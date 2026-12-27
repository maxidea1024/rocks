#include <Config/ConfigContext.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/WorldPhysicsSettings.h>
#include <World/World.h>

namespace rocks {

PhysicsSettings WorldPhysicsSettings(const World& world) noexcept {
    const config::ConfigContext* context = world.Settings();
    const void* registered =
        context != nullptr ? context->FindSettings(GeneratedType<PhysicsSettings>::Id()) : nullptr;
    return registered != nullptr ? *static_cast<const PhysicsSettings*>(registered)
                                 : PhysicsSettings{};
}

} // namespace rocks
