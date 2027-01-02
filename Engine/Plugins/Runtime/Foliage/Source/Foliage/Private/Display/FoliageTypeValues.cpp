// 식생 타입 에셋의 값 사본(Docs/Design/Foliage 8.5절).
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionProfileTable.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Foliage/FoliageTypeStaticMesh.generated.h>
#include <Foliage/FoliageTypeStaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <Object/ValueCopy.h>
#include <Object/ValueSame.h>
#include <World/World.h>

#include "FoliageTypeValues.h"

namespace rocks {

namespace {

// 타입 에셋이 hard로 가리키는 object를 컴포넌트가 쓰는 soft 참조로 바꾼다. null이면 out이 빈다.
template <class T>
Result<void> CopyFoliageReference(const FoliageTypeOrigin& origin, ObjectHandle object,
                                  SoftObjectRef<T>& out) noexcept {
    if (object.IsNull()) {
        return out.TryAssign(AssetId{}, StringView());
    }

    auto package = OutermostPackageId(origin.registry, origin.access, object);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    if (package.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    AssetId asset = package.Value();
    if (origin.manager != nullptr) {
        // 언어별 판을 읽었으면 원본을 적는다. 컴포넌트가 요청할 때 다시 고른다.
        auto source = origin.manager->SourceAssetOf(asset);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        asset = source.Value();
    }

    String path(FoliageAllocator());
    if (auto named = origin.registry.GetObjectPath(origin.access, object, path); !named) {
        return named;
    }

    return out.TryAssign(asset, path.View());
}

Result<void> AddFoliageMaterial(const FoliageTypeOrigin& origin, ObjectHandle material,
                                FoliageMeshLook& look) noexcept {
    auto added = look.overrideMaterials.TryEmplaceBack(FoliageAllocator());
    return added ? CopyFoliageReference(origin, material, *added.Value())
                 : Result<void>::Failure(added.Error());
}

Result<void> CopyFoliageLook(const FoliageTypeOrigin& origin, const FoliageTypeStaticMesh& type,
                             FoliageMeshLook& look) noexcept {
    auto copied = CopyFoliageReference(origin, type.mesh.Handle(), look.mesh);
    for (usize slot = 0; copied && slot < type.overrideMaterials.Size(); ++slot) {
        copied = AddFoliageMaterial(origin, type.overrideMaterials[slot], look);
    }

    return copied;
}

bool CheckFoliageType(const FoliageType& type, FoliageTypeReadFailure& failure) noexcept {
    auto valid = type.ValidateValues();
    if (!valid) {
        failure = {valid.Error(), "some of its values are out of range"};
    }

    return valid.IsOk();
}

int32 ScaleFoliageDistance(int32 distance, bool isScaled, float scale) noexcept {
    if (!isScaled || distance == 0) {
        return distance;
    }

    return math::Max(static_cast<int32>(static_cast<double>(distance) * scale), 1);
}

} // namespace

Result<FoliageMeshLook> FoliageMeshLook::Read(AssetManager& assets,
                                              const AssetLease& lease) noexcept {
    using Out = Result<FoliageMeshLook>;
    FoliageMeshLook look;
    Result<void> copied = Result<void>::Success();
    auto opened = assets.With(lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = assets.Registry();
        const ObjectAccessContext& access = registry.OwnerAccess();
        auto type = registry.Resolve<FoliageTypeStaticMesh>(access, object);
        auto borrowed =
            type ? type.Value().Get() : Result<FoliageTypeStaticMesh*>::Failure(type.Error());
        copied = borrowed ? CopyFoliageLook({registry, access, &assets}, *borrowed.Value(), look)
                          : Result<void>::Failure(borrowed.Error());
    });
    copied = opened ? Move(copied) : Move(opened);
    return copied ? Out::Success(Move(look)) : Out::Failure(copied.Error());
}

Result<void> FoliageMeshLook::ApplyTo(StaticMeshComponent& component) const noexcept {
    if (auto set = component.SetStaticMesh(mesh); !set) {
        return set;
    }

    for (usize slot = 0; slot < overrideMaterials.Size(); ++slot) {
        // 빈 칸은 메시의 재질을 쓴다.
        if (overrideMaterials[slot].asset.IsNull()) {
            continue;
        }

        if (auto set = component.SetMaterial(static_cast<int32>(slot), overrideMaterials[slot]);
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

SharedPtr<FoliageTypeValues> FoliageTypeValues::TryRead(const ComponentAssetReady& ready,
                                                        FoliageTypeReadFailure& failure) noexcept {
    SharedPtr<FoliageTypeValues> values;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        values = TryReadObject({registry, registry.OwnerAccess(), ready.manager}, object, failure);
    });
    if (!opened) {
        failure = {opened.Error(), "it could not be read"};
    }

    return values;
}

SharedPtr<FoliageTypeValues>
FoliageTypeValues::TryReadObject(const FoliageTypeOrigin& origin, ObjectHandle type,
                                 FoliageTypeReadFailure& failure) noexcept {
    failure = {ErrorCode::OutOfMemory, "there is not enough memory"};
    auto made = SharedPtr<FoliageTypeValues>::TryMake(FoliageAllocator());
    if (!made) {
        return {};
    }

    failure = {ErrorCode::NotFound, "it could not be read"};
    FoliageTypeValues& values = *made.Value();
    if (auto actor = origin.registry.Resolve<FoliageTypeActor>(origin.access, type)) {
        auto borrowed = actor.Value().Get();
        if (borrowed) {
            values.Read(origin, *borrowed.Value(), failure);
        } else {
            failure.error = borrowed.Error();
        }
    } else if (auto mesh = origin.registry.Resolve<FoliageTypeStaticMesh>(origin.access, type)) {
        auto borrowed = mesh.Value().Get();
        if (borrowed) {
            values.Read(origin, *borrowed.Value(), failure);
        } else {
            failure.error = borrowed.Error();
        }
    } else {
        failure = {mesh.Error(), "it places neither static meshes nor actors"};
    }

    return failure.error == ErrorCode::None ? Move(made.Value()) : SharedPtr<FoliageTypeValues>();
}

void FoliageTypeValues::Read(const FoliageTypeOrigin& origin, const FoliageTypeActor& type,
                             FoliageTypeReadFailure& failure) noexcept {
    if (type.PlacesActors()) {
        // Actor가 스스로 보인다. 값이 틀려도 이미 놓은 Actor는 그대로다.
        placesActors = true;
        failure.error = ErrorCode::None;
        return;
    }

    ReadShown(origin, type, failure);
}

void FoliageTypeValues::Read(const FoliageTypeOrigin& origin, const FoliageTypeStaticMesh& type,
                             FoliageTypeReadFailure& failure) noexcept {
    ReadShown(origin, type, failure);
}

template <class Type>
void FoliageTypeValues::ReadShown(const FoliageTypeOrigin& origin, const Type& type,
                                  FoliageTypeReadFailure& failure) noexcept {
    if (!CheckFoliageType(type, failure)) {
        return;
    }

    auto copied = CopyFrom(type);
    if (copied) {
        copied = CopyPieces(origin, type);
    }

    if (copied && pieces.IsEmpty()) {
        failure = {ErrorCode::NotFound, "it has no mesh"};
        return;
    }

    failure.error = copied ? ErrorCode::None : copied.Error();
}

Result<void> FoliageTypeValues::CopyFrom(const FoliageType& type) noexcept {
    mobility = type.mobility;
    startCullDistance = type.startCullDistance;
    endCullDistance = type.endCullDistance;
    castShadow = type.castShadow;
    castDynamicShadow = type.castDynamicShadow;
    castContactShadow = type.castContactShadow;
    castStaticShadow = type.castStaticShadow;
    castShadowAsTwoSided = type.castShadowAsTwoSided;
    affectDynamicIndirectLighting = type.affectDynamicIndirectLighting;
    affectDistanceFieldLighting = type.affectDistanceFieldLighting;
    receivesDecals = type.receivesDecals;
    visibleInRayTracing = type.visibleInRayTracing;
    visibleInReflectionCaptures = type.visibleInReflectionCaptures;
    evaluateWorldPositionOffset = type.evaluateWorldPositionOffset;
    worldPositionOffsetDisableDistance = type.worldPositionOffsetDisableDistance;
    lightingChannels = type.lightingChannels;
    renderCustomDepth = type.renderCustomDepth;
    customDepthStencilWriteMask = type.customDepthStencilWriteMask;
    customDepthStencilValue = type.customDepthStencilValue;
    translucencySortPriority = type.translucencySortPriority;
    virtualTextureCullMips = type.virtualTextureCullMips;
    virtualTextureMainPass = type.virtualTextureMainPass;
    navigationGeometryExport = type.navigationGeometryExport;
    enableDensityScaling = type.enableDensityScaling;
    enableCullDistanceScaling = type.enableCullDistanceScaling;
    enableDiscardOnLoad = type.enableDiscardOnLoad;
    if (auto copied =
            detail::TryCopyValue(virtualTextures, type.virtualTextures, FoliageAllocator());
        !copied) {
        return copied;
    }

    if (auto copied = collisionProfileName.TryAssign(type.collisionProfileName.View()); !copied) {
        return copied;
    }

    return detail::TryCopyValue(bodySettings, type.bodySettings, FoliageAllocator());
}

Result<void> FoliageTypeValues::CopyPieces(const FoliageTypeOrigin& origin,
                                           const FoliageTypeStaticMesh& type) noexcept {
    if (type.mesh.Handle().IsNull()) {
        return Result<void>::Success();
    }

    auto added = pieces.TryEmplaceBack();
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    FoliageMeshPiece& piece = *added.Value();
    auto copied = CopyFoliageLook(origin, type, piece);
    return copied ? piece.transforms.TryPushBack(Transform{}) : Move(copied);
}

Result<void> FoliageTypeValues::CopyPieces(const FoliageTypeOrigin& origin,
                                           const FoliageTypeActor& type) noexcept {
    for (usize index = 0; index < type.pieces.Size(); ++index) {
        const FoliageActorPiece& source = type.pieces[index];
        // 지운 메시의 자리다. 나머지는 보인다.
        if (source.mesh.Handle().IsNull() || source.transforms.IsEmpty()) {
            continue;
        }

        auto added = pieces.TryEmplaceBack();
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        FoliageMeshPiece& piece = *added.Value();
        piece.hasOffsets = true;
        piece.part = static_cast<uint32>(index);
        auto copied = CopyFoliageReference(origin, source.mesh.Handle(), piece.mesh);
        for (uint32 slot = 0; copied && slot < source.materialCount; ++slot) {
            copied =
                AddFoliageMaterial(origin, type.pieceMaterials[source.firstMaterial + slot], piece);
        }

        if (copied) {
            copied = piece.transforms.TryAppend(source.transforms.View());
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

bool FoliageTypeValues::IsSame(const FoliageTypeValues& other) const noexcept {
    if (placesActors || other.placesActors) {
        return placesActors == other.placesActors;
    }

    return mobility == other.mobility && startCullDistance == other.startCullDistance &&
           endCullDistance == other.endCullDistance && castShadow == other.castShadow &&
           castDynamicShadow == other.castDynamicShadow &&
           castContactShadow == other.castContactShadow &&
           castStaticShadow == other.castStaticShadow &&
           castShadowAsTwoSided == other.castShadowAsTwoSided &&
           affectDynamicIndirectLighting == other.affectDynamicIndirectLighting &&
           affectDistanceFieldLighting == other.affectDistanceFieldLighting &&
           receivesDecals == other.receivesDecals &&
           visibleInRayTracing == other.visibleInRayTracing &&
           visibleInReflectionCaptures == other.visibleInReflectionCaptures &&
           evaluateWorldPositionOffset == other.evaluateWorldPositionOffset &&
           worldPositionOffsetDisableDistance == other.worldPositionOffsetDisableDistance &&
           lightingChannels == other.lightingChannels &&
           renderCustomDepth == other.renderCustomDepth &&
           customDepthStencilWriteMask == other.customDepthStencilWriteMask &&
           customDepthStencilValue == other.customDepthStencilValue &&
           translucencySortPriority == other.translucencySortPriority &&
           virtualTextures == other.virtualTextures &&
           virtualTextureCullMips == other.virtualTextureCullMips &&
           virtualTextureMainPass == other.virtualTextureMainPass &&
           collisionProfileName.View() == other.collisionProfileName.View() &&
           detail::SameValue(bodySettings, other.bodySettings) &&
           navigationGeometryExport == other.navigationGeometryExport &&
           enableDensityScaling == other.enableDensityScaling &&
           enableCullDistanceScaling == other.enableCullDistanceScaling &&
           enableDiscardOnLoad == other.enableDiscardOnLoad && HasSamePieces(other);
}

bool FoliageTypeValues::HasSamePieces(const FoliageTypeValues& other) const noexcept {
    if (pieces.Size() != other.pieces.Size()) {
        return false;
    }

    for (usize index = 0; index < pieces.Size(); ++index) {
        const FoliageMeshPiece& left = pieces[index];
        const FoliageMeshPiece& right = other.pieces[index];
        if (!(left.mesh == right.mesh) || !(left.overrideMaterials == right.overrideMaterials) ||
            left.part != right.part || left.hasOffsets != right.hasOffsets ||
            left.transforms.Size() != right.transforms.Size()) {
            return false;
        }

        for (usize slot = 0; slot < left.transforms.Size(); ++slot) {
            const Transform& from = left.transforms[slot];
            const Transform& to = right.transforms[slot];
            if (!(from.translation == to.translation) || !(from.rotation == to.rotation) ||
                !(from.scale == to.scale)) {
                return false;
            }
        }
    }

    return true;
}

bool FoliageTypeValues::HasCollision(const World& world) const noexcept {
    const CollisionProfile* profile =
        world.CollisionProfiles().FindProfile(collisionProfileName.View());
    const CollisionEnabled enabled =
        profile != nullptr ? profile->collisionEnabled : bodySettings.collisionEnabled;
    return enabled != CollisionEnabled::NoCollision;
}

int32 FoliageTypeValues::ScaledStartCullDistance(float scale) const noexcept {
    return ScaleFoliageDistance(startCullDistance, enableCullDistanceScaling, scale);
}

int32 FoliageTypeValues::ScaledEndCullDistance(float scale) const noexcept {
    return ScaleFoliageDistance(endCullDistance, enableCullDistanceScaling, scale);
}

Result<void> FoliageTypeValues::Apply(FoliageInstancedStaticMeshComponent& component, usize index,
                                      bool hasCollision, float cullDistanceScale) const noexcept {
    const FoliageMeshPiece& piece = pieces[index];
    component.SetMobility(mobility);
    // 식생 모드가 필요한 동안만 집히게 한다(FoliageWorldSubsystem::SetPickable).
    component.SetSelectable(false);
    component.SetGenerateOverlapEvents(false);
    component.SetSupportRemoveAtSwap(true);
    if (auto set = component.SetNavigationGeometryExport(navigationGeometryExport); !set) {
        return set;
    }

    if (auto set = ApplyCollision(component, hasCollision); !set) {
        return set;
    }

    if (auto set = piece.ApplyTo(component); !set) {
        return set;
    }

    component.SetCullDistances(ScaledStartCullDistance(cullDistanceScale),
                               ScaledEndCullDistance(cullDistanceScale));
    return ApplyRendering(component, hasCollision);
}

Result<void> FoliageTypeValues::ApplyCollision(FoliageInstancedStaticMeshComponent& component,
                                               bool hasCollision) const noexcept {
    // 충돌은 메시가 아니라 타입이 정한다.
    component.SetUseDefaultCollision(false);
    if (!hasCollision) {
        if (auto set = component.SetCollisionEnabled(CollisionEnabled::NoCollision); !set) {
            return set;
        }

        return component.SetDisableCollision(true);
    }

    if (auto set = component.SetCollisionProfileName(collisionProfileName.View()); !set) {
        return set;
    }

    return component.SetBodySettings(bodySettings);
}

Result<void> FoliageTypeValues::ApplyRendering(FoliageInstancedStaticMeshComponent& component,
                                               bool hasCollision) const noexcept {
    component.SetCastShadow(castShadow);
    component.SetCastDynamicShadow(castDynamicShadow);
    component.SetCastContactShadow(castContactShadow);
    // 켜도 구운 자료에 항목이 없으면 렌더 장면이 이동 물체의 그림자로 그린다(BakedInstanceOrigin).
    component.SetCastStaticShadow(OccludesBakedLight(hasCollision));
    component.SetCastShadowAsTwoSided(castShadowAsTwoSided);
    component.SetAffectDynamicIndirectLighting(affectDynamicIndirectLighting);
    component.SetAffectDistanceFieldLighting(affectDistanceFieldLighting);
    component.SetReceivesDecals(receivesDecals);
    component.SetVisibleInRayTracing(visibleInRayTracing);
    component.SetVisibleInReflectionCaptures(visibleInReflectionCaptures);
    component.SetEvaluateWorldPositionOffset(evaluateWorldPositionOffset);
    component.SetLightingChannels(lightingChannels);
    component.SetRenderCustomDepth(renderCustomDepth);
    component.SetTranslucencySortPriority(translucencySortPriority);
    if (auto set =
            component.SetWorldPositionOffsetDisableDistance(worldPositionOffsetDisableDistance);
        !set) {
        return set;
    }

    if (auto set = component.SetCustomDepthStencilWriteMask(customDepthStencilWriteMask); !set) {
        return set;
    }

    if (auto set = component.SetCustomDepthStencilValue(customDepthStencilValue); !set) {
        return set;
    }

    if (auto set = component.SetVirtualTextures(virtualTextures.View()); !set) {
        return set;
    }

    if (auto set = component.SetVirtualTextureCullMips(virtualTextureCullMips); !set) {
        return set;
    }

    return component.SetVirtualTextureMainPass(virtualTextureMainPass);
}

} // namespace rocks
