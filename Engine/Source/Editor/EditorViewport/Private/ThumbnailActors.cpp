#include <EditorViewport/ThumbnailActors.h>

#include <Core/Math/BoxSphereBounds.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <EditorViewport/MeshThumbnail.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::editor {

namespace {

// 스킨 메시의 자세를 계산하는 프레임 번호다(무대는 Tick하지 않으므로 늘 같은 값이다).
constexpr uint64 ThumbnailActorsPoseFrame = 1;

} // namespace

ThumbnailActors::ThumbnailActors(Allocator& allocator, AssetThumbnailStage& stage) noexcept
    : allocator_(allocator), stage_(stage), actors_(allocator), meshes_(allocator) {
}

ThumbnailActors::~ThumbnailActors() noexcept {
    stage_.TakeOff(static_cast<const Array<ObjectHandle>&>(actors_).View());
}

Result<void> ThumbnailActors::Take(Array<ObjectHandle>&& actors) noexcept {
    if (!actors_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    actors_ = Move(actors);
    for (const ObjectHandle actor : actors_) {
        if (auto collected = CollectMeshes(actor); !collected) {
            return collected;
        }
    }

    // 보이는 메시가 없으면 그림이 없는 에셋이다.
    return meshes_.IsEmpty() ? Result<void>::Failure(ErrorCode::Unsupported)
                             : Result<void>::Success();
}

// actor의 보이는 메시 컴포넌트를 담는다. 게임에서 숨는 것은 무대에서도 숨긴다. 무대는 게임
// World가 아니어서 그대로 두면 보인다.
Result<void> ThumbnailActors::CollectMeshes(ObjectHandle actor) noexcept {
    World& world = stage_.GetWorld();
    auto count = world.GetComponents(actor, {});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    Array<ObjectHandle> components(allocator_);
    if (auto resized = components.TryResize(count.Value()); !resized) {
        return resized;
    }

    if (count = world.GetComponents(actor, components.View()); !count) {
        return Result<void>::Failure(count.Error());
    }

    auto isActorHidden =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.IsHidden(); });
    if (!isActorHidden) {
        return Result<void>::Failure(isActorHidden.Error());
    }

    for (const ObjectHandle component : components) {
        // SceneComponent가 아니면 보이는 것이 아니다.
        auto isShown =
            world.With<SceneComponent>(component, [&isActorHidden](SceneComponent& value) noexcept {
                if (isActorHidden.Value() || value.IsHiddenInGame()) {
                    value.SetVisibility(false);
                }

                return value.IsVisible();
            });
        if (!isShown || !isShown.Value() || !IsMesh(component)) {
            continue;
        }

        if (auto stored = meshes_.TryPushBack(component); !stored) {
            return stored;
        }
    }

    return Result<void>::Success();
}

bool ThumbnailActors::IsMesh(ObjectHandle component) noexcept {
    World& world = stage_.GetWorld();
    return world.With<StaticMeshComponent>(component, [](StaticMeshComponent&) noexcept {}) ||
           world.With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent&) noexcept {});
}

// 메시와 머티리얼 로드가 끝났는가다(실패로 끝난 것도 끝난 것이다).
Result<bool> ThumbnailActors::AreMeshesReady() noexcept {
    for (const ObjectHandle mesh : meshes_) {
        auto isReady = stage_.GetWorld().With<MeshComponent>(
            mesh, [](MeshComponent& value) noexcept { return value.IsReadyToStart(); });
        if (!isReady || !isReady.Value()) {
            return isReady;
        }
    }

    return Result<bool>::Success(true);
}

Result<bool> ThumbnailActors::Frame() noexcept {
    auto isReady = AreMeshesReady();
    if (!isReady || !isReady.Value()) {
        return isReady;
    }

    World& world = stage_.GetWorld();
    for (const ObjectHandle mesh : meshes_) {
        // SkeletalMeshComponent가 아니면 하지 않는다.
        (void)world.With<SkeletalMeshComponent>(
            mesh, [](SkeletalMeshComponent& value) noexcept { value.RefreshBoneTransforms(); });
    }

    Optional<ComponentBounds> bounds;
    for (const ObjectHandle mesh : meshes_) {
        auto added = AddBounds(mesh, bounds);
        if (!added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (!bounds) {
        // 고른 메시가 없거나 모두 로드하지 못했다. 까닭은 컴포넌트가 남겼다.
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    const ComponentBounds& all = *bounds;
    const auto framed =
        stage_.Frame({.bounds = {all.origin - all.boxExtent, all.origin + all.boxExtent},
                      .radius = all.sphereRadius,
                      .pitch = MeshThumbnailPitch,
                      .yaw = MeshThumbnailYaw});
    return framed ? Result<bool>::Success(true) : Result<bool>::Failure(framed.Error());
}

// 로드된 메시면 그 경계를 bounds에 합친다. 스킨 메시는 skinning도 계산한다.
Result<void> ThumbnailActors::AddBounds(ObjectHandle mesh,
                                        Optional<ComponentBounds>& bounds) noexcept {
    World& world = stage_.GetWorld();
    const auto add = [&bounds](const ComponentBounds& one) noexcept {
        bounds = bounds ? UnionBoxSphereBounds(*bounds, one) : one;
    };
    auto skinned = world.With<SkinnedMeshComponent>(
        mesh, [&add](SkinnedMeshComponent& value) noexcept -> Result<void> {
            if (value.LoadedSkinnedMesh() == nullptr) {
                return Result<void>::Success();
            }

            if (auto refreshed = value.RefreshSkinning(ThumbnailActorsPoseFrame); !refreshed) {
                return refreshed;
            }

            add(value.Bounds());
            return Result<void>::Success();
        });
    if (skinned || skinned.Error() != ErrorCode::TypeMismatch) {
        return skinned;
    }

    return world.With<StaticMeshComponent>(mesh, [&add](StaticMeshComponent& value) noexcept {
        if (value.HasLoadedMeshInfo()) {
            add(value.Bounds());
        }
    });
}

} // namespace rocks::editor
