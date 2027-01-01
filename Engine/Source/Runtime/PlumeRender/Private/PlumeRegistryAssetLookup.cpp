#include "PlumeRegistryAssetLookup.h"

#include <AssetRuntime/OutermostPackage.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/World.h>

#include "PlumeWorldAssetManager.h"

namespace rocks {

namespace {

// object가 T 객체면 그 outermost Package id다(아니면 null id). 에셋 객체는 에셋 매니저 Registry의
// 것이라 그 Registry의 실행 문맥을 연다: World 프레임(BuildParticles 등) 안에서는 World 문맥이
// 열려 있어 다른 Registry의 Borrow를 Get이 WrongContext로 거부한다(ObjectRefs.h Borrow::Get).
template <class T>
AssetId RegistryAssetOf(World& world, ObjectHandle object) noexcept {
    AssetManager* manager = PlumeWorldAssetManager(world);
    if (manager == nullptr || object.IsNull()) {
        return AssetId();
    }

    ObjectRegistry& registry = manager->Registry();
    const ObjectAccessContext access = registry.OwnerAccess();
    if (object.registry != registry.HandleDomain()) {
        return AssetId();
    }

    const ObjectAccessScope scope(access);
    if (!registry.Resolve<T>(access, object)) {
        return AssetId();
    }

    auto id = OutermostPackageId(registry, access, object);
    return id ? id.Value() : AssetId();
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
    AssetManager* manager = PlumeWorldAssetManager(world_);
    if (manager == nullptr) {
        return Result<AssetLease>::Success(AssetLease());
    }

    return manager->AcquireResidentLease(asset);
}

} // namespace rocks
