#include "PlumeRegistryAssetMeshInfo.h"

#include <EnginePlume/PlumeRegistryMeshRenderInfoLookup.h>
#include <Plume/PlumeMeshRenderInfo.h>

#include "PlumeWorldAssetManager.h"

namespace rocks {

Result<PlumeMeshRenderInfoStatus>
PlumeRegistryAssetMeshInfo::Find(ObjectHandle mesh, PlumeMeshRenderInfo& out) const noexcept {
    AssetManager* manager = PlumeWorldAssetManager(world_);
    if (manager == nullptr) {
        out.Clear();
        return Result<PlumeMeshRenderInfoStatus>::Success(PlumeMeshRenderInfoStatus::NotFound);
    }

    return PlumeRegistryMeshRenderInfoLookup(manager->Registry()).Find(mesh, out);
}

bool PlumeRegistryAssetMeshInfo::IsMaterial(ObjectHandle object) const noexcept {
    AssetManager* manager = PlumeWorldAssetManager(world_);
    return manager != nullptr &&
           PlumeRegistryMeshRenderInfoLookup(manager->Registry()).IsMaterial(object);
}

bool PlumeRegistryAssetMeshInfo::IsLiveMesh(ObjectHandle mesh) const noexcept {
    AssetManager* manager = PlumeWorldAssetManager(world_);
    return manager != nullptr &&
           PlumeRegistryMeshRenderInfoLookup(manager->Registry()).IsLiveMesh(mesh);
}

} // namespace rocks
