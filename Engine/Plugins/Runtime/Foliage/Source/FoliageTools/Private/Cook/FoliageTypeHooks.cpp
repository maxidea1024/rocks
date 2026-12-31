#include "FoliageTypeHooks.h"

#include <AssetRuntime/AssetBoundsExtension.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Move.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <MeshTools/StaticMeshSourceBounds.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

Result<bool> ReadFoliageMeshBounds(Allocator& allocator, ObjectRegistry& registry,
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

// 조각을 모두 합친 상자다. Actor를 놓는 타입은 칸에 그릴 것이 없으므로 거짓이다. 크기를 모르는
// 조각이 있어도 거짓이다. 작게 답하면 그 조각이 늦게 올라온다.
Result<bool> ReadFoliagePieceBounds(Allocator& allocator, ObjectRegistry& registry,
                                    const ObjectAccessContext& access, ObjectHandle object,
                                    Box<double>& box) noexcept {
    using Out = Result<bool>;
    auto borrowed = registry.Resolve<FoliageTypeActor>(access, object);
    auto type =
        borrowed ? borrowed.Value().Get() : Result<FoliageTypeActor*>::Failure(borrowed.Error());
    if (!type) {
        return Out::Failure(type.Error());
    }

    const FoliageTypeActor& actor = *type.Value();
    if (actor.PlacesActors() || actor.pieces.IsEmpty()) {
        return Out::Success(false);
    }

    Box<double> all = Box<double>::Empty();
    for (usize index = 0; index < actor.pieces.Size(); ++index) {
        const FoliageActorPiece& piece = actor.pieces[index];
        Box<double> mesh;
        auto known = piece.mesh.Handle().IsNull()
                         ? Out::Success(false)
                         : ReadStaticMeshSourceBounds(allocator, registry, access,
                                                      piece.mesh.Handle(), mesh);
        if (!known || !known.Value()) {
            return known;
        }

        BoxSphereBounds<double> local;
        local.origin = mesh.Center();
        local.boxExtent = mesh.HalfExtents();
        for (const Transform& place : piece.transforms) {
            const BoxSphereBounds<double> placed =
                TransformBoxSphereBounds(local, place.ToMatrix(), BoundsSphereRule::BoxExtent);
            all = all.ExpandedToInclude(placed.origin - placed.boxExtent)
                      .ExpandedToInclude(placed.origin + placed.boxExtent);
        }
    }

    box = all;
    return Out::Success(true);
}

constexpr AssetBoundsHook FoliageMeshBoundsHook{&ReadFoliageMeshBounds};
constexpr AssetBoundsHook FoliagePieceBoundsHook{&ReadFoliagePieceBounds};

Result<void> RegisterFoliageBoundsHook(AssetTypeHookTable& table, TypeId type,
                                       const AssetBoundsHook& hook,
                                       Array<AssetTypeHookRegistration>& tokens) noexcept {
    AssetTypeHooks hooks;
    hooks.extension = &hook;
    hooks.extensionKind = AssetBoundsExtension;
    auto registered = table.Register(type, hooks);
    return registered ? tokens.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace

Result<void> RegisterFoliageTypeHooks(void*, AssetTypeHookTable& table,
                                      Array<AssetTypeHookRegistration>& tokens) noexcept {
    auto registered = RegisterFoliageBoundsHook(table, GeneratedType<FoliageTypeStaticMesh>::Id(),
                                                FoliageMeshBoundsHook, tokens);
    return registered ? RegisterFoliageBoundsHook(table, GeneratedType<FoliageTypeActor>::Id(),
                                                  FoliagePieceBoundsHook, tokens)
                      : Move(registered);
}

} // namespace rocks
