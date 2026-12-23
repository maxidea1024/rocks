#include "PrefabThumbnail.h"

#include "EditorThumbnailsLog.h"
#include "ThumbnailAssetLoad.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <EditorViewport/MeshThumbnail.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabSpawn.h>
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
constexpr uint64 PrefabThumbnailPoseFrame = 1;

// Prefab 한 벌을 무대에 놓고 찍는 일감이다. 무대의 World는 Tick하지 않고 BeginPlay도 하지 않는다.
class PrefabThumbnailJob final : public AssetThumbnailJob {
public:
    PrefabThumbnailJob(Allocator& allocator, AssetThumbnailStage& stage, AssetManager& assets,
                       int32 size) noexcept
        : allocator_(allocator), stage_(stage), assets_(assets), cache_(allocator),
          actors_(allocator), meshes_(allocator), size_(size) {
    }

    ~PrefabThumbnailJob() noexcept override {
        stage_.Stop();
        World& world = stage_.GetWorld();
        for (const ObjectHandle actor : actors_) {
            // 부모와 함께 이미 사라진 Actor도 있다.
            auto destroyed = world.DestroyActor(actor);
            if (!destroyed && destroyed.Error() != ErrorCode::StaleHandle &&
                destroyed.Error() != ErrorCode::Destroyed) {
                Log::Warning(LogEditorThumbnails,
                             "A prefab thumbnail actor could not be taken off the stage ({Error})",
                             ErrorCodeName(destroyed.Error()));
            }
        }
    }

    Result<void> Start(AssetId prefab, TypeId type) noexcept {
        return load_.Start(allocator_, assets_, prefab, type);
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        if (!isPlaced_) {
            auto loaded = load_.IsLoaded();
            if (!loaded || !loaded.Value()) {
                return loaded;
            }

            if (auto placed = Place(); !placed) {
                return Result<bool>::Failure(placed.Error());
            }

            isPlaced_ = true;
        }

        auto isReady = AreMeshesReady();
        if (!isReady || !isReady.Value()) {
            return isReady;
        }

        if (auto framed = Frame(); !framed) {
            return Result<bool>::Failure(framed.Error());
        }

        size = IntVec2(size_, size_);
        return Result<bool>::Success(true);
    }

    Result<void> Draw(ui::UiTextureId target) noexcept override {
        return stage_.Draw(target);
    }

    Result<bool> IsDrawn() noexcept override {
        return Result<bool>::Success(stage_.IsDrawn());
    }

private:
    // 무대에 한 벌을 놓고 보일 메시를 고른다. 실패해도 놓은 것은 소멸자가 거둔다.
    Result<void> Place() noexcept {
        if (auto attached = cache_.AttachDiscardObserver(assets_); !attached) {
            return attached;
        }

        World& world = stage_.GetWorld();
        auto prefabs = PrefabWorld::Create(allocator_,
                                           {.world = &world, .cache = &cache_, .assets = &assets_});
        if (!prefabs) {
            return Result<void>::Failure(prefabs.Error());
        }

        prefabs_ = Move(prefabs.Value());
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        auto spawned = SpawnPrefab(*prefabs_, load_.Lease(), params);
        if (!spawned) {
            return Result<void>::Failure(spawned.Error());
        }

        actors_ = Move(spawned.Value().actors);
        for (const ObjectHandle actor : actors_) {
            if (auto collected = CollectMeshes(actor); !collected) {
                return collected;
            }
        }

        // 메시가 없는 Prefab은 그림이 없는 에셋이다.
        return meshes_.IsEmpty() ? Result<void>::Failure(ErrorCode::Unsupported)
                                 : Result<void>::Success();
    }

    // actor의 보이는 메시 컴포넌트를 담는다. 게임에서 숨는 것은 무대에서도 숨긴다. 무대는 게임
    // World가 아니어서 그대로 두면 보인다.
    Result<void> CollectMeshes(ObjectHandle actor) noexcept {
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
            auto isShown = world.With<SceneComponent>(
                component, [&isActorHidden](SceneComponent& value) noexcept {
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

    bool IsMesh(ObjectHandle component) noexcept {
        World& world = stage_.GetWorld();
        return world.With<StaticMeshComponent>(component, [](StaticMeshComponent&) noexcept {}) ||
               world.With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent&) noexcept {});
    }

    // 메시와 머티리얼 로드가 끝났는가다(실패로 끝난 것도 끝난 것이다).
    Result<bool> AreMeshesReady() noexcept {
        for (const ObjectHandle mesh : meshes_) {
            auto isReady = stage_.GetWorld().With<MeshComponent>(
                mesh, [](MeshComponent& value) noexcept { return value.IsReadyToStart(); });
            if (!isReady || !isReady.Value()) {
                return isReady;
            }
        }

        return Result<bool>::Success(true);
    }

    // 스킨 메시를 세우고 카메라를 맞춘다.
    Result<void> Frame() noexcept {
        World& world = stage_.GetWorld();
        // leader의 자세가 follower보다 먼저여야 하므로 자세를 모두 구한 뒤 skinning을 계산한다.
        for (const ObjectHandle mesh : meshes_) {
            // SkeletalMeshComponent가 아니면 하지 않는다.
            (void)world.With<SkeletalMeshComponent>(
                mesh, [](SkeletalMeshComponent& value) noexcept { value.RefreshBoneTransforms(); });
        }

        Optional<ComponentBounds> bounds;
        for (const ObjectHandle mesh : meshes_) {
            auto added = AddBounds(mesh, bounds);
            if (!added) {
                return added;
            }
        }

        if (!bounds) {
            // 고른 메시가 없거나 모두 로드하지 못했다. 까닭은 컴포넌트가 남겼다.
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const ComponentBounds& all = *bounds;
        return stage_.Frame({.bounds = {all.origin - all.boxExtent, all.origin + all.boxExtent},
                             .radius = all.sphereRadius,
                             .pitch = MeshThumbnailPitch,
                             .yaw = MeshThumbnailYaw});
    }

    // 로드된 메시면 그 경계를 bounds에 합친다. 스킨 메시는 skinning도 계산한다.
    Result<void> AddBounds(ObjectHandle mesh, Optional<ComponentBounds>& bounds) noexcept {
        World& world = stage_.GetWorld();
        const auto add = [&bounds](const ComponentBounds& one) noexcept {
            bounds = bounds ? UnionBoxSphereBounds(*bounds, one) : one;
        };
        auto skinned = world.With<SkinnedMeshComponent>(
            mesh, [&add](SkinnedMeshComponent& value) noexcept -> Result<void> {
                if (value.LoadedSkinnedMesh() == nullptr) {
                    return Result<void>::Success();
                }

                if (auto refreshed = value.RefreshSkinning(PrefabThumbnailPoseFrame); !refreshed) {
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

    Allocator& allocator_;
    AssetThumbnailStage& stage_;
    AssetManager& assets_;
    // 놓는 순서의 거꾸로 부순다: World 장부, 원형, 에셋.
    ThumbnailAssetLoad load_;
    PrefabArchetypeCache cache_;
    UniquePtr<PrefabWorld> prefabs_;
    Array<ObjectHandle> actors_;
    Array<ObjectHandle> meshes_;
    int32 size_ = 0;
    bool isPlaced_ = false;
};

} // namespace

Result<UniquePtr<AssetThumbnailJob>> MakePrefabThumbnail(const AssetThumbnailArgs& args) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.assets == nullptr || !args.stage.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto stage = args.stage.Execute();
    if (!stage) {
        return Made::Failure(stage.Error());
    }

    auto job = UniquePtr<PrefabThumbnailJob>::TryMake(args.allocator, args.allocator,
                                                      *stage.Value(), *args.assets, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto started = job.Value()->Start(args.asset, args.type); !started) {
        return Made::Failure(started.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace rocks::editor
