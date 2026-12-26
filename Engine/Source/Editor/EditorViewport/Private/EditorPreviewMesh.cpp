#include <EditorViewport/EditorPreviewMesh.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Object/SoftObjectRef.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 미리보기 World에 놓는 메시다(Docs/Design/RocksStrata 48.4절 6).
namespace rocks::editor {

namespace {

template <typename ActorType, typename ReadComponent>
Result<void> SpawnPreviewActor(World& world, ReadComponent&& read, ObjectHandle& actor,
                               ObjectHandle& component) noexcept {
    auto spawned = world.SpawnActor<ActorType>();
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    actor = spawned.Value();
    auto found = world.With<ActorType>(actor, read);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    component = found.Value();
    return Result<void>::Success();
}

// 미리보기 World는 Tick하지 않아 지운 액터를 치우는 단계가 없다. 여기서 바로 치운다.
void DestroyPreviewActor(World& world, ObjectHandle actor) noexcept {
    Result<void> destroyed = world.DestroyActor(actor);
    if (destroyed) {
        destroyed = world.Settle();
    }

    if (!destroyed) {
        Log::Error(LogEditorViewport,
                   "The last mesh of the preview World {Name} could not be removed ({Error})",
                   world.Name(), ErrorCodeName(destroyed.Error()));
    }
}

} // namespace

Result<void> EditorPreviewMesh::Show(World& world, EditorPreviewMeshKind kind,
                                     AssetId mesh) noexcept {
    if (world_ == &world && kind_ == kind) {
        return Assign(mesh);
    }

    ObjectHandle actor{};
    ObjectHandle component{};
    if (auto spawned = Spawn(world, kind, actor, component); !spawned) {
        if (!actor.IsNull()) {
            DestroyPreviewActor(world, actor);
        }

        return spawned;
    }

    if (world_ != nullptr) {
        DestroyPreviewActor(*world_, actor_);
    }

    world_ = &world;
    kind_ = kind;
    actor_ = actor;
    component_ = component;
    return Assign(mesh);
}

void EditorPreviewMesh::Forget() noexcept {
    world_ = nullptr;
    actor_ = {};
    component_ = {};
}

Result<void> EditorPreviewMesh::Spawn(World& world, EditorPreviewMeshKind kind, ObjectHandle& actor,
                                      ObjectHandle& component) noexcept {
    if (kind == EditorPreviewMeshKind::Skeletal) {
        return SpawnPreviewActor<SkeletalMeshActor>(
            world,
            [](SkeletalMeshActor& value) noexcept { return value.SkeletalMeshComponentHandle(); },
            actor, component);
    }

    return SpawnPreviewActor<StaticMeshActor>(
        world, [](StaticMeshActor& value) noexcept { return value.StaticMeshComponentHandle(); },
        actor, component);
}

Result<void> EditorPreviewMesh::Assign(AssetId mesh) noexcept {
    if (kind_ == EditorPreviewMeshKind::Skeletal) {
        SoftObjectRef<SkinnedAsset> reference(allocator_);
        if (auto assigned = reference.TryAssign(mesh, {}); !assigned) {
            return assigned;
        }

        return world_->With<SkeletalMeshComponent>(
            component_, [&reference](SkeletalMeshComponent& value) noexcept {
                return value.SetSkinnedAsset(reference);
            });
    }

    SoftObjectRef<StaticMesh> reference(allocator_);
    if (auto assigned = reference.TryAssign(mesh, {}); !assigned) {
        return assigned;
    }

    return world_->With<StaticMeshComponent>(component_,
                                             [&reference](StaticMeshComponent& value) noexcept {
                                                 return value.SetStaticMesh(reference);
                                             });
}

Result<void> EditorPreviewMesh::Update(int32 forcedLodModel) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (kind_ == EditorPreviewMeshKind::Static) {
        return world_->With<StaticMeshComponent>(
            component_, [forcedLodModel](StaticMeshComponent& value) noexcept {
                return value.SetForcedLodModel(forcedLodModel);
            });
    }

    // World가 멈춘 동안에도 LOD와 메시를 따르게, Tick이 하던 LOD 고르기와 skinning을 여기서도
    // 한다(기준 자세라 LOD나 메시가 바뀔 때만 다시 구한다).
    const uint64 frame = world_->LastStep().frameIndex;
    return world_->With<SkeletalMeshComponent>(
        component_, [forcedLodModel, frame](SkeletalMeshComponent& value) noexcept {
            if (auto forced = value.SetForcedLodModel(forcedLodModel); !forced) {
                return forced;
            }

            // 자동은 정적 메시처럼 LOD 0(Minimum LOD 아래면 그 LOD)이다. 렌더가 고른 값이
            // 없으면 컴포넌트는 앞 LOD에 머문다.
            value.SetDesiredLodFromRender(0);
            (void)value.UpdateLodStatus();
            if (value.LoadedSkinnedMesh() == nullptr ||
                (value.HasSkinningFrame() && value.SkinningLod() == value.RenderLod())) {
                return Result<void>::Success();
            }

            return value.RefreshSkinning(frame);
        });
}

EditorPreviewMeshState EditorPreviewMesh::Read() const noexcept {
    if (world_ == nullptr) {
        return {};
    }

    const auto stateOf = [](auto& value, bool isLoaded) noexcept {
        return EditorPreviewMeshState{.isPending = value.IsMeshLoadPending(),
                                      .isLoaded = isLoaded,
                                      .slots = value.NumMaterials(),
                                      .lod = value.RenderLod(),
                                      .bounds = isLoaded ? value.Bounds() : ComponentBounds{}};
    };
    const Result<EditorPreviewMeshState> read =
        kind_ == EditorPreviewMeshKind::Skeletal
            ? world_->With<SkeletalMeshComponent>(
                  component_,
                  [&stateOf](SkeletalMeshComponent& value) noexcept {
                      return stateOf(value, value.LoadedSkinnedMesh() != nullptr);
                  })
            : world_->With<StaticMeshComponent>(
                  component_, [&stateOf](StaticMeshComponent& value) noexcept {
                      return stateOf(value, value.HasLoadedMeshInfo());
                  });
    return read ? read.Value() : EditorPreviewMeshState{};
}

} // namespace rocks::editor
