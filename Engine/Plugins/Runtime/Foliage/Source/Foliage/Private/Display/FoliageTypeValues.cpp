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
#include <World/World.h>

#include "FoliageTypeValues.h"

namespace rocks {

namespace {

// 타입 에셋이 hard로 가리키는 object를 컴포넌트가 쓰는 soft 참조로 바꾼다. null이면 out이 빈다.
template <class T>
Result<void> CopyFoliageReference(const ComponentAssetReady& ready, ObjectHandle object,
                                  SoftObjectRef<T>& out) noexcept {
    if (object.IsNull()) {
        return out.TryAssign(AssetId{}, StringView());
    }

    ObjectRegistry& registry = ready.manager->Registry();
    auto package = OutermostPackageId(registry, registry.OwnerAccess(), object);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    if (package.Value().IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 언어별 판을 읽었으면 원본을 적는다. 컴포넌트가 요청할 때 다시 고른다.
    auto source = ready.manager->SourceAssetOf(package.Value());
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    String path(FoliageAllocator());
    if (auto named = registry.GetObjectPath(registry.OwnerAccess(), object, path); !named) {
        return named;
    }

    return out.TryAssign(source.Value(), path.View());
}

Result<void> AddFoliageMaterial(const ComponentAssetReady& ready, ObjectHandle material,
                                FoliageMeshPiece& piece) noexcept {
    auto added = piece.overrideMaterials.TryEmplaceBack(FoliageAllocator());
    return added ? CopyFoliageReference(ready, material, *added.Value())
                 : Result<void>::Failure(added.Error());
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

SharedPtr<FoliageTypeValues> FoliageTypeValues::TryRead(const ComponentAssetReady& ready,
                                                        FoliageTypeReadFailure& failure) noexcept {
    failure = {ErrorCode::OutOfMemory, "there is not enough memory"};
    auto made = SharedPtr<FoliageTypeValues>::TryMake(FoliageAllocator());
    if (!made) {
        return {};
    }

    FoliageTypeValues& values = *made.Value();
    failure = {ErrorCode::NotFound, "it could not be read"};
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        Result<void> copied = Result<void>::Success();
        if (auto actor = registry.Resolve<FoliageTypeActor>(registry.OwnerAccess(), object)) {
            auto borrowed = actor.Value().Get();
            if (!borrowed) {
                failure.error = borrowed.Error();
                return;
            }

            const FoliageTypeActor& type = *borrowed.Value();
            if (type.PlacesActors()) {
                // Actor가 스스로 보인다. 값이 틀려도 이미 놓은 Actor는 그대로다.
                values.placesActors = true;
                failure.error = ErrorCode::None;
                return;
            }

            if (!CheckFoliageType(type, failure)) {
                return;
            }

            copied = values.CopyFrom(type);
            if (copied) {
                copied = values.CopyPieces(ready, type);
            }
        } else {
            auto pointer = registry.Resolve<FoliageTypeStaticMesh>(registry.OwnerAccess(), object);
            if (!pointer) {
                failure = {pointer.Error(), "it places neither static meshes nor actors"};
                return;
            }

            auto borrowed = pointer.Value().Get();
            if (!borrowed) {
                failure.error = borrowed.Error();
                return;
            }

            const FoliageTypeStaticMesh& type = *borrowed.Value();
            if (!CheckFoliageType(type, failure)) {
                return;
            }

            copied = values.CopyFrom(type);
            if (copied) {
                copied = values.CopyPiece(ready, type);
            }
        }

        if (copied && values.pieces.IsEmpty()) {
            failure = {ErrorCode::NotFound, "it has no mesh"};
            return;
        }

        failure.error = copied ? ErrorCode::None : copied.Error();
    });
    if (!opened) {
        failure.error = opened.Error();
    }

    return failure.error == ErrorCode::None ? Move(made.Value()) : SharedPtr<FoliageTypeValues>();
}

Result<void> FoliageTypeValues::CopyFrom(const FoliageType& type) noexcept {
    mobility = type.mobility;
    startCullDistance = type.startCullDistance;
    endCullDistance = type.endCullDistance;
    castShadow = type.castShadow;
    castDynamicShadow = type.castDynamicShadow;
    castContactShadow = type.castContactShadow;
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

Result<void> FoliageTypeValues::CopyPiece(const ComponentAssetReady& ready,
                                          const FoliageTypeStaticMesh& type) noexcept {
    if (type.mesh.Handle().IsNull()) {
        return Result<void>::Success();
    }

    auto added = pieces.TryEmplaceBack();
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    FoliageMeshPiece& piece = *added.Value();
    auto copied = CopyFoliageReference(ready, type.mesh.Handle(), piece.mesh);
    for (usize slot = 0; copied && slot < type.overrideMaterials.Size(); ++slot) {
        copied = AddFoliageMaterial(ready, type.overrideMaterials[slot], piece);
    }

    return copied ? piece.transforms.TryPushBack(Transform{}) : Move(copied);
}

Result<void> FoliageTypeValues::CopyPieces(const ComponentAssetReady& ready,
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
        auto copied = CopyFoliageReference(ready, source.mesh.Handle(), piece.mesh);
        for (uint32 slot = 0; copied && slot < source.materialCount; ++slot) {
            copied =
                AddFoliageMaterial(ready, type.pieceMaterials[source.firstMaterial + slot], piece);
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
    const Array<SoftObjectRef<MaterialBase>>& overrideMaterials = piece.overrideMaterials;
    component.SetMobility(mobility);
    // 고르는 것은 식생 모드의 몫이다. 내비게이션은 인스턴스마다의 갱신이 들어온 뒤에 켠다.
    component.SetSelectable(false);
    component.SetCanEverAffectNavigation(false);
    component.SetGenerateOverlapEvents(false);
    component.SetSupportRemoveAtSwap(true);
    if (auto set = ApplyCollision(component, hasCollision); !set) {
        return set;
    }

    if (auto set = component.SetStaticMesh(piece.mesh); !set) {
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

    component.SetCullDistances(ScaledStartCullDistance(cullDistanceScale),
                               ScaledEndCullDistance(cullDistanceScale));
    return ApplyRendering(component);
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

Result<void>
FoliageTypeValues::ApplyRendering(FoliageInstancedStaticMeshComponent& component) const noexcept {
    component.SetCastShadow(castShadow);
    component.SetCastDynamicShadow(castDynamicShadow);
    component.SetCastContactShadow(castContactShadow);
    // 구운 그림자는 식생을 구울 수 있게 된 뒤에 켠다(Docs/Design/Foliage 8.9절).
    component.SetCastStaticShadow(false);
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
