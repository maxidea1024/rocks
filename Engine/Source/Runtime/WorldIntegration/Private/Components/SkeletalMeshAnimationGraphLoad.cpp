#include <Animation/AnimationClip.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "AnimationGraphSharedRead.h"
#include "SkeletalMeshAnimationCompositions.h"

// 애니메이션 그래프의 로드다(Docs/Design/AnimationGraph 15.2절). 등록되어 있고 모드가
// AnimationGraph인 동안 자리 하나를 쥔다.
namespace rocks {

namespace skeletal_mesh_animation_graph_load {

constexpr LogCategory LogSkeletalMeshAnimationGraphLoad{
    "WorldIntegration.SkeletalMeshAnimationGraphLoad"};

} // namespace skeletal_mesh_animation_graph_load

bool SkeletalMeshComponent::IsAnimationGraphLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentAnimationGraphAssetSlot);
}

void SkeletalMeshComponent::OnGraphReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 읽는다.
    ErrorCode error = ready.error;
    SharedPtr<const AnimationGraphShared> shared;
    if (error == ErrorCode::None) {
        auto read = ReadAnimationGraphShared(ready);
        if (read) {
            shared = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 읽어 둔 그래프로 계속 재생한다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    const bool isPostProcess = ready.slot == ComponentPostProcessGraphAssetSlot;
    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
            const auto fail = [&]() noexcept {
                if (!isPostProcess) {
                    component.OnAnimationGraphLoadFailed();
                }
            };
            if (error != ErrorCode::None) {
                Log::Warning(skeletal_mesh_animation_graph_load::LogSkeletalMeshAnimationGraphLoad,
                             "Animation graph {Asset} failed to load: {Error}", ready.asset,
                             ErrorCodeName(error));
                fail();
                return;
            }

            auto applied = isPostProcess
                               ? component.ApplyLoadedPostProcessGraph(ready.asset, shared)
                               : component.ApplyLoadedAnimationGraph(ready.asset, shared);
            if (!applied) {
                // loader가 늦은 통지를 이미 거르므로 계약 위반이거나 할당 실패다.
                Log::Error(skeletal_mesh_animation_graph_load::LogSkeletalMeshAnimationGraphLoad,
                           "Animation graph {Asset} load copy was rejected: {Error}", ready.asset,
                           ErrorCodeName(applied.Error()));
                fail();
            }
        });
}

void SkeletalMeshComponent::OnAnimationGraphLoadFailed() noexcept {
    if (animationCompositions_) {
        animationCompositions_->CheckPlayingSlots(*this);
    }
}

void SkeletalMeshComponent::RequestGraphLoad() noexcept {
    if (animationGraph_.IsNull()) {
        return;
    }

    if (animationGraph_.objectPath.ByteCount() != 0) {
        Log::Warning(skeletal_mesh_animation_graph_load::LogSkeletalMeshAnimationGraphLoad,
                     "Animation graph {Asset} is not loaded: sub-object paths are not supported",
                     animationGraph_.asset);
        return;
    }

    RequestGraphAsset(animationGraph_.asset, ComponentAnimationGraphAssetSlot);
}

void SkeletalMeshComponent::RequestGraphAsset(AssetId asset, uint32 slot) noexcept {
    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(skeletal_mesh_animation_graph_load::LogSkeletalMeshAnimationGraphLoad,
                         "Animation graph {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         asset);
        }

        return;
    }

    auto requested =
        loader->Request(Handle(), slot, asset, GeneratedType<AnimationGraph>::Id(), &OnGraphReady);
    if (!requested) {
        Log::Warning(skeletal_mesh_animation_graph_load::LogSkeletalMeshAnimationGraphLoad,
                     "Animation graph {Asset} could not be requested: {Error}", asset,
                     ErrorCodeName(requested.Error()));
    }
}

void SkeletalMeshComponent::ReleaseGraphLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentAnimationGraphAssetSlot);
    }
}

} // namespace rocks
