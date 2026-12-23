#include <EditorViewport/MeshThumbnail.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <Material/MaterialBase.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialShaderTraitsFixed.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>
#include <RenderData/RenderMaterialDesc.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>

// 메시로 찍는 썸네일이다(Docs/Design/RocksStrata 52.4절 3·7).
namespace rocks::editor {

namespace {

// 스킨 메시의 자세를 계산하는 프레임 번호다(무대는 Tick하지 않으므로 늘 같은 값이다).
constexpr uint64 MeshThumbnailPoseFrame = 1;

// Surface 도메인인가다. 특성을 읽지 못하면 오류다.
Result<bool> IsSurfaceMaterial(const render::RenderMaterialDesc& desc) noexcept {
    if (desc.artifacts.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    material::MaterialShaderTraitsFixed traits;
    usize consumed = 0;
    if (auto read = material::ReadMaterialShaderTraitsFixed(desc.artifacts[0].traits.View(), traits,
                                                            consumed);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    return Result<bool>::Success(traits.domain == MaterialDomain::Surface);
}

// 정적 메시를 놓는 법이다(MeshThumbnailJob의 Subject).
struct StaticMeshSubject {
    using ActorType = StaticMeshActor;
    using ComponentType = StaticMeshComponent;

    static ObjectHandle ComponentOf(const StaticMeshActor& actor) noexcept {
        return actor.StaticMeshComponentHandle();
    }

    static Result<void> Assign(StaticMeshComponent& component, AssetId mesh,
                               Allocator& allocator) noexcept {
        SoftObjectRef<StaticMesh> reference(allocator);
        if (auto assigned = reference.TryAssign(mesh, {}); !assigned) {
            return assigned;
        }

        return component.SetStaticMesh(reference);
    }

    static bool IsLoaded(const StaticMeshComponent& component) noexcept {
        return component.HasLoadedMeshInfo();
    }

    static Result<void> Pose(StaticMeshComponent& component) noexcept {
        (void)component;
        return Result<void>::Success();
    }
};

// 스킨 메시를 놓는 법이다.
struct SkeletalMeshSubject {
    using ActorType = SkeletalMeshActor;
    using ComponentType = SkeletalMeshComponent;

    static ObjectHandle ComponentOf(const SkeletalMeshActor& actor) noexcept {
        return actor.SkeletalMeshComponentHandle();
    }

    static Result<void> Assign(SkeletalMeshComponent& component, AssetId mesh,
                               Allocator& allocator) noexcept {
        SoftObjectRef<SkinnedAsset> reference(allocator);
        if (auto assigned = reference.TryAssign(mesh, {}); !assigned) {
            return assigned;
        }

        return component.SetSkinnedAsset(reference);
    }

    static bool IsLoaded(const SkeletalMeshComponent& component) noexcept {
        return component.LoadedSkinnedMesh() != nullptr;
    }

    // 무대의 World는 Tick하지 않는다. 로드 직후의 기본 자세로 skinning을 한 번 계산한다.
    static Result<void> Pose(SkeletalMeshComponent& component) noexcept {
        return component.RefreshSkinning(MeshThumbnailPoseFrame);
    }
};

template <typename Subject>
class MeshThumbnailJob final : public AssetThumbnailJob {
    using ActorType = typename Subject::ActorType;
    using ComponentType = typename Subject::ComponentType;

public:
    MeshThumbnailJob(AssetThumbnailStage& stage, ShellSceneRendering& scenes,
                     const MeshThumbnailDesc& desc, int32 size) noexcept
        : stage_(stage), scenes_(scenes), desc_(desc), size_(size) {
    }

    ~MeshThumbnailJob() noexcept override {
        stage_.Stop();
        if (actor_.IsNull()) {
            return;
        }

        if (auto destroyed = stage_.GetWorld().DestroyActor(actor_); !destroyed) {
            Log::Warning(LogEditorViewport,
                         "The thumbnail mesh could not be taken off the stage ({Error})",
                         ErrorCodeName(destroyed.Error()));
        }
    }

    // 무대에 메시를 놓는다. 실패해도 놓은 것은 소멸자가 거둔다.
    Result<void> Place(Allocator& allocator) noexcept {
        World& world = stage_.GetWorld();
        auto actor = world.SpawnActor<ActorType>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        actor_ = actor.Value();
        auto component = world.With<ActorType>(
            actor_, [](ActorType& value) noexcept { return Subject::ComponentOf(value); });
        if (!component) {
            return Result<void>::Failure(component.Error());
        }

        component_ = component.Value();
        SoftObjectRef<MaterialBase> material(allocator);
        const bool hasMaterial = !desc_.material.IsNull();
        if (hasMaterial) {
            if (auto assigned = material.TryAssign(desc_.material, {}); !assigned) {
                return assigned;
            }
        }

        return world.With<ComponentType>(
            component_, [this, &allocator, &material, hasMaterial](ComponentType& value) noexcept {
                if (hasMaterial) {
                    if (auto set = value.SetMaterial(0, material); !set) {
                        return set;
                    }
                }

                return Subject::Assign(value, desc_.mesh, allocator);
            });
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        // 로드 상태와 경계다.
        struct MeshState {
            bool isPending = false;
            bool isLoaded = false;
            ComponentBounds bounds{};
            ErrorCode error = ErrorCode::None;
        };

        auto read = stage_.GetWorld().template With<ComponentType>(
            component_, [](ComponentType& value) noexcept {
                MeshState state;
                state.isPending = value.IsMeshLoadPending();
                state.isLoaded = Subject::IsLoaded(value);
                if (state.isLoaded) {
                    if (auto posed = Subject::Pose(value); !posed) {
                        state.error = posed.Error();
                    }

                    state.bounds = value.Bounds();
                }

                return state;
            });
        if (!read) {
            return Result<bool>::Failure(read.Error());
        }

        const MeshState& state = read.Value();
        if (!state.isLoaded) {
            // 로드하지 못한 까닭은 컴포넌트가 남겼다.
            return state.isPending ? Result<bool>::Success(false)
                                   : Result<bool>::Failure(ErrorCode::NotFound);
        }

        if (state.error != ErrorCode::None) {
            return Result<bool>::Failure(state.error);
        }

        const ComponentBounds& bounds = state.bounds;
        if (auto framed = stage_.Frame(
                {.bounds = {bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent},
                 .radius = bounds.sphereRadius,
                 .pitch = desc_.pitch,
                 .yaw = desc_.yaw});
            !framed) {
            return Result<bool>::Failure(framed.Error());
        }

        size = IntVec2(size_, size_);
        return Result<bool>::Success(true);
    }

    Result<void> Draw(ui::UiTextureId target) noexcept override {
        return stage_.Draw(target);
    }

    Result<bool> IsDrawn() noexcept override {
        const bool isDrawn = stage_.IsDrawn();
        if (desc_.material.IsNull()) {
            return Result<bool>::Success(isDrawn);
        }

        // 그릴 수 없는 머티리얼은 다른 로드를 기다리지 않고 바로 안다.
        auto isReady = IsMaterialReady(isDrawn);
        if (!isReady || !isReady.Value()) {
            return isReady;
        }

        return Result<bool>::Success(isDrawn);
    }

private:
    // 머티리얼을 제 모습으로 그릴 준비가 됐는가다. 렌더러는 쓸 수 없는 머티리얼 대신 기본
    // 머티리얼을 그리므로 그런 머티리얼은 오류다. isDrawn은 무대가 다 그렸는가다.
    Result<bool> IsMaterialReady(bool isDrawn) const noexcept {
        MaterialRenderInfo info;
        const MaterialRenderCache* materials = scenes_.Materials();
        const RenderSceneConnection* connection = scenes_.SceneConnection();
        if (materials == nullptr || connection == nullptr) {
            return Result<bool>::Failure(ErrorCode::NotReady);
        }

        if (!materials->Find(desc_.material, info)) {
            // 장면이 아직 머티리얼을 청하지 않았다. 다 그렸는데도 없으면 쓸 수 없는 것이다.
            return isDrawn ? Result<bool>::Failure(ErrorCode::NotFound)
                           : Result<bool>::Success(false);
        }

        if (info.state != MaterialRenderState::Ready || info.desc == nullptr) {
            return info.error != ErrorCode::None ? Result<bool>::Failure(info.error)
                                                 : Result<bool>::Success(false);
        }

        if (info.refreshFailed) {
            // 그려진 것은 마지막으로 성공한 앞 판이다.
            return Result<bool>::Failure(ErrorCode::DependencyFailed);
        }

        auto isSurface = IsSurfaceMaterial(*info.desc);
        if (!isSurface) {
            return Result<bool>::Failure(isSurface.Error());
        }

        if (!isSurface.Value()) {
            return Result<bool>::Failure(ErrorCode::Unsupported);
        }

        const RenderSceneShaderReadiness shaders = connection->ShaderReadinessOf(desc_.material);
        return IsRenderSceneShaderFatal(shaders)
                   ? Result<bool>::Failure(ErrorCode::DependencyFailed)
                   : Result<bool>::Success(shaders != RenderSceneShaderReadiness::Waiting);
    }

    AssetThumbnailStage& stage_;
    ShellSceneRendering& scenes_;
    MeshThumbnailDesc desc_;
    ObjectHandle actor_{};
    ObjectHandle component_{};
    int32 size_ = 0;
};

template <typename Subject>
Result<UniquePtr<AssetThumbnailJob>> PlaceMeshThumbnail(const AssetThumbnailArgs& args,
                                                        AssetThumbnailStage& stage,
                                                        const MeshThumbnailDesc& desc) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    auto job = UniquePtr<MeshThumbnailJob<Subject>>::TryMake(
        args.allocator, stage, *args.preview.scenes, desc, args.maxSize);
    if (!job) {
        return Made::Failure(job.Error());
    }

    if (auto placed = job.Value()->Place(args.allocator); !placed) {
        return Made::Failure(placed.Error());
    }

    return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
}

} // namespace

Result<UniquePtr<AssetThumbnailJob>> MakeMeshThumbnail(const AssetThumbnailArgs& args,
                                                       const MeshThumbnailDesc& desc) noexcept {
    using Made = Result<UniquePtr<AssetThumbnailJob>>;
    if (args.preview.scenes == nullptr || !args.stage.IsBound()) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto stage = args.stage.Execute();
    if (!stage) {
        return Made::Failure(stage.Error());
    }

    return desc.kind == MeshThumbnailKind::Skeletal
               ? PlaceMeshThumbnail<SkeletalMeshSubject>(args, *stage.Value(), desc)
               : PlaceMeshThumbnail<StaticMeshSubject>(args, *stage.Value(), desc);
}

} // namespace rocks::editor
