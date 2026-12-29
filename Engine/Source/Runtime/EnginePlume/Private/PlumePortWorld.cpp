#include "PlumePortWorld.h"

#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

// 엔진 객체 포트의 World 쪽 찾기다(Docs/Design/Plume/09-DataPorts 9.17.2절).
namespace rocks {

PlumePortWorld PlumePortWorldOf(const PlumeSystemInstance& instance) noexcept {
    PlumePortWorld out;
    out.plume = PlumeWorldSubsystem::FromInstance(instance);
    if (out.plume == nullptr) {
        return out;
    }

    out.world = out.plume->GetWorld();
    out.effectComponent = out.plume->OwnerComponent(instance);
    const ComponentAssetLoader* loader =
        out.world != nullptr ? out.world->GetSubsystem<ComponentAssetLoader>() : nullptr;
    out.manager = loader != nullptr ? loader->Manager() : nullptr;
    return out;
}

bool PlumePortAlive(World* world, ObjectHandle handle) noexcept {
    if (world == nullptr || handle.IsNull()) {
        return false;
    }

    return static_cast<bool>(world->Objects().AcquireType(world->Access(), handle));
}

} // namespace rocks
