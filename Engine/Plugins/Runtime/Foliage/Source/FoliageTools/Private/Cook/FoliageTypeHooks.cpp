#include "FoliageTypeHooks.h"

#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Move.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <MeshTools/StaticMeshSourceBounds.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

Result<bool> ReadFoliageTypeBounds(Allocator& allocator, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle object,
                                   Box<double>& box) noexcept {
    auto borrowed = registry.Resolve<FoliageTypeStaticMesh>(access, object);
    auto type = borrowed ? borrowed.Value().Get()
                         : Result<FoliageTypeStaticMesh*>::Failure(borrowed.Error());
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    const ObjectHandle mesh = type.Value()->mesh.Handle();
    return mesh.IsNull() ? Result<bool>::Success(false)
                         : ReadStaticMeshSourceBounds(allocator, registry, access, mesh, box);
}

constexpr AssetBoundsHook FoliageTypeBoundsHook{&ReadFoliageTypeBounds};

} // namespace

Result<void> RegisterFoliageTypeHooks(void*, AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    AssetTypeHooks hooks;
    hooks.extension = &FoliageTypeBoundsHook;
    hooks.extensionKind = AssetBoundsExtension;
    auto registered = table.Register(GeneratedType<FoliageTypeStaticMesh>::Id(), hooks);
    return registered ? tokens.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace rocks
