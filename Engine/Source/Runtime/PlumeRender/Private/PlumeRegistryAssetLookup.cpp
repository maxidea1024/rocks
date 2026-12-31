#include "PlumeRegistryAssetLookup.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/World.h>

namespace rocks {

namespace {

// World의 에셋 매니저다(로더나 매니저가 없으면 null).
AssetManager* RegistryManagerOf(World& world) noexcept {
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr ? loader->Manager() : nullptr;
}

// object가 T 객체면 그 outermost Package id다(아니면 null id).
template <class T>
AssetId RegistryAssetOf(World& world, ObjectHandle object) noexcept {
    AssetManager* manager = RegistryManagerOf(world);
    if (manager == nullptr || object.IsNull()) {
        return AssetId();
    }

    ObjectRegistry& registry = manager->Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    if (object.registry != registry.HandleDomain() || !registry.Resolve<T>(access, object)) {
        return AssetId();
    }

    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return AssetId();
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return AssetId();
    }

    auto value = package.Value().Get();
    return value ? value.Value()->Id() : AssetId();
}

} // namespace

AssetId PlumeRegistryAssetLookup::MaterialAsset(ObjectHandle object) const noexcept {
    return RegistryAssetOf<MaterialBase>(world_, object);
}

AssetId PlumeRegistryAssetLookup::TextureAsset(ObjectHandle object) const noexcept {
    return RegistryAssetOf<Texture>(world_, object);
}

AssetId PlumeRegistryAssetLookup::MeshAsset(ObjectHandle object) const noexcept {
    return RegistryAssetOf<StaticMesh>(world_, object);
}

Result<AssetLease> PlumeRegistryAssetLookup::AcquireMeshLease(AssetId asset) const noexcept {
    AssetManager* manager = RegistryManagerOf(world_);
    if (manager == nullptr) {
        return Result<AssetLease>::Success(AssetLease());
    }

    return manager->AcquireResidentLease(asset);
}

} // namespace rocks
