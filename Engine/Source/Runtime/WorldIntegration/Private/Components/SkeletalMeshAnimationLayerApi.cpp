#include <Animation/AnimationClip.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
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
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPostProcess.h"
#include "SkinnedMeshNameText.h"

// SkeletalMeshComponent의 애니메이션 레이어다(Docs/Design/AnimationGraph 19.8절). 고른 것을
// 기억하고 로드를 부탁한다. 인스턴스에 넣는 것은 SkeletalMeshGraphLayers.cpp에 있다.
namespace rocks {

namespace skeletal_mesh_animation_layer_api {

constexpr LogCategory LogSkeletalMeshAnimationLayer{"WorldIntegration.SkeletalMeshAnimationLayer"};

NameLease LayerText(const SkeletalMeshComponent& component, Name layer) noexcept {
    const SkinnedMeshShared* const mesh = component.LoadedSkinnedMesh();
    return mesh != nullptr ? MeshNameText(*mesh, layer) : NameLease();
}

} // namespace skeletal_mesh_animation_layer_api

// --- 고르기 ---

Result<void>
SkeletalMeshComponent::SetAnimationLayer(Name layer,
                                         const SoftObjectRef<AnimationGraph>& graph) noexcept {
    const AnimationLayerChoice choice{layer, &graph};
    return ChooseAnimationLayers(Span<const AnimationLayerChoice>(&choice, 1));
}

Result<void> SkeletalMeshComponent::ResetAnimationLayer(Name layer) noexcept {
    const AnimationLayerChoice choice{layer, nullptr};
    return ChooseAnimationLayers(Span<const AnimationLayerChoice>(&choice, 1));
}

Result<void>
SkeletalMeshComponent::SetAnimationLayers(Span<const AnimationLayerChoice> choices) noexcept {
    return ChooseAnimationLayers(choices);
}

Result<void>
SkeletalMeshComponent::ChooseAnimationLayers(Span<const AnimationLayerChoice> choices) noexcept {
    Array<SkeletalMeshLayerChange> changes(clipLocal_.GetAllocator());
    if (auto reserved = changes.TryReserve(choices.Size()); !reserved) {
        return reserved;
    }

    const bool isPostProcess = !choices.IsEmpty() && IsPostProcessPath(choices[0].layer);
    for (const AnimationLayerChoice& choice : choices) {
        // 주 그래프와 후처리 그래프는 같은 갱신에 바뀐다고 약속할 수 없다.
        if (choice.layer.IsNone() || IsPostProcessPath(choice.layer) != isPostProcess) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const SkeletalMeshLayerChange& other : changes) {
            if (other.path == choice.layer) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        SkeletalMeshLayerChange change;
        change.path = choice.layer;
        if (choice.graph != nullptr) {
            if (auto valid = choice.graph->Validate(); !valid) {
                return valid;
            }

            if (choice.graph->objectPath.ByteCount() != 0) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            change.graph = choice.graph->asset;
        }

        (void)changes.TryPushBack(change);
    }

    if (isPostProcess) {
        if (auto opened = OpenPostProcessValues(); !opened) {
            return opened;
        }

        if (auto chosen = postProcess_->playback.ChooseLayers(changes.View()); !chosen) {
            return chosen;
        }

        RefreshPostProcessLayerLoads();
        PlacePostProcessLayers();
        return Result<void>::Success();
    }

    if (animationGraph_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto ensured = EnsureGraphPlayback(); !ensured) {
        return ensured;
    }

    if (auto chosen = graphPlayback_->ChooseLayers(changes.View()); !chosen) {
        return chosen;
    }

    RefreshAnimationLayerLoads();
    PlaceAnimationLayers();
    return Result<void>::Success();
}

AssetId SkeletalMeshComponent::AnimationLayer(Name layer) const noexcept {
    const SkeletalMeshGraphPlayback* const playback = FindPlayback(layer);
    return playback != nullptr ? playback->ChosenLayer(layer) : AssetId{};
}

bool SkeletalMeshComponent::IsAnimationLayerLoadPending(Name layer) const noexcept {
    const SkeletalMeshGraphPlayback* const playback = FindPlayback(layer);
    if (playback == nullptr) {
        return false;
    }

    // 고른 것만 기억하고 자리를 놓았으면 기다리는 로드가 없다. 후처리 그래프를 정할 메시가 아직
    // 오지 않았으면 레이어는 그 뒤에 로드하므로 기다리는 것으로 본다.
    const auto holdsPostProcess = [&]() noexcept {
        return !postProcess_->held.IsNull() ||
               (IsMeshLoadPending() && AllowsPostProcess() && !ChosenPostProcessGraph());
    };
    const bool holdsLoads =
        playback->Role() == SkeletalMeshGraphRole::PostProcess ? holdsPostProcess() : holdsGraph_;
    return holdsLoads && playback->IsLayerPending(layer);
}

bool SkeletalMeshComponent::HasPendingAnimationLayers() const noexcept {
    return holdsGraph_ && graphPlayback_ && graphPlayback_->HasPendingLayers();
}

// --- 넣기 ---

void SkeletalMeshComponent::PlaceAnimationLayers() noexcept {
    if (IsAnimationGraphPlaying()) {
        graphPlayback_->PlaceLayers(LoadedSkinnedMeshShared());
        RefreshAnimationLayerLoads();
        return;
    }

    StartAnimationGraph();
}

void SkeletalMeshComponent::PlacePostProcessLayers() noexcept {
    if (IsPostProcessPlaying()) {
        postProcess_->playback.PlaceLayers(LoadedSkinnedMeshShared());
        RefreshPostProcessLayerLoads();
        return;
    }

    StartPostProcess();
}

void SkeletalMeshComponent::OnAnimationLayersPlaced() noexcept {
    // 새 레이어의 관성은 컴포넌트가 이어 줄 수 있다. 요청이 온 프레임부터 섞으려면 pose를 기억한다.
    if (graphPlayback_->Instance().UsesComponentInertia()) {
        if (auto ensured = EnsureInertialPose(); !ensured) {
            Log::Warning(skeletal_mesh_animation_layer_api::LogSkeletalMeshAnimationLayer,
                         "Animation graph {Asset} may switch its pose without an inertial blend: "
                         "{Error}",
                         animationGraph_.asset, ErrorCodeName(ensured.Error()));
        }
    }

    // 보이는 Slot 노드가 달라졌을 수 있다.
    if (animationCompositions_) {
        animationCompositions_->OnAnimationLayersChanged(*this);
    }
}

Result<void> SkeletalMeshComponent::ApplyLoadedAnimationLayer(
    Name layer, AssetId requested, SharedPtr<const AnimationGraphShared> shared) noexcept {
    SkeletalMeshGraphPlayback* const playback = FindPlayback(layer);
    const bool isPostProcess =
        playback != nullptr && playback->Role() == SkeletalMeshGraphRole::PostProcess;
    const bool holdsLoads = isPostProcess ? !postProcess_->held.IsNull() : holdsGraph_;
    if (playback == nullptr || !holdsLoads || !shared || requested.IsNull() ||
        !playback->SetLayerData(layer, requested, Move(shared), LoadedSkinnedMeshShared())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (isPostProcess) {
        PlacePostProcessLayers();
    } else {
        PlaceAnimationLayers();
    }

    return Result<void>::Success();
}

// --- 로드 ---

void SkeletalMeshComponent::RefreshAnimationLayerLoads() noexcept {
    if (graphPlayback_) {
        RefreshLayerLoads(*graphPlayback_, ComponentAnimationLayerAssetSlotFirst, holdsGraph_);
    }
}

void SkeletalMeshComponent::RefreshPostProcessLayerLoads() noexcept {
    if (postProcess_) {
        RefreshLayerLoads(postProcess_->playback, ComponentPostProcessLayerAssetSlotFirst,
                          !postProcess_->held.IsNull());
    }
}

void SkeletalMeshComponent::RefreshLayerLoads(SkeletalMeshGraphPlayback& playback, uint32 firstSlot,
                                              bool holdsLoads) noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr) {
        return;
    }

    SkeletalMeshAnimationLayers& layers = playback.Layers();
    const auto releaseUnused = [&]() noexcept {
        const auto released = layers.TakeReleasedSlots();
        for (uint32 slot = 0; slot < ComponentAnimationLayerAssetSlotCount; ++slot) {
            if (((released >> slot) & 1) != 0) {
                loader->Release(Handle(), firstSlot + slot);
            }
        }
    };
    releaseUnused();
    // manager가 없는 호스트는 ApplyLoadedAnimationLayer로 넣는다.
    if (!holdsLoads || loader->Manager() == nullptr) {
        return;
    }

    for (usize index = 0; index < layers.All().Size();) {
        SkeletalMeshAnimationLayer& layer = layers.All()[index];
        if (layer.isRequested || layer.IsLoaded()) {
            ++index;
            continue;
        }

        auto requested =
            loader->Request(Handle(), firstSlot + layer.slot, layer.graph,
                            GeneratedType<AnimationGraph>::Id(), &OnAnimationLayerReady);
        if (requested) {
            layer.isRequested = true;
            ++index;
            continue;
        }

        Log::Warning(skeletal_mesh_animation_layer_api::LogSkeletalMeshAnimationLayer,
                     "Animation layer {Layer} graph {Asset} could not be requested: {Error}",
                     skeletal_mesh_animation_layer_api::LayerText(*this, layer.path).View(),
                     layer.graph, ErrorCodeName(requested.Error()));
        layers.NoteFailure({.path = layer.path,
                            .graph = layer.graph,
                            .placement = AnimationLayerPlacement::LoadFailed,
                            .error = requested.Error()});
        layers.Remove(layer);
    }

    releaseUnused();
}

void SkeletalMeshComponent::OnAnimationLayerReady(const ComponentAssetReady& ready) noexcept {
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
    const bool isPostProcess = ready.slot >= ComponentPostProcessLayerAssetSlotFirst;
    const uint32 slot = ready.slot - (isPostProcess ? ComponentPostProcessLayerAssetSlotFirst
                                                    : ComponentAnimationLayerAssetSlotFirst);
    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
            // 자리를 놓으면 통지가 오지 않으므로 늘 있다.
            SkeletalMeshGraphPlayback* playback = component.graphPlayback_.Get();
            if (isPostProcess) {
                playback = component.postProcess_ ? &component.postProcess_->playback : nullptr;
            }

            SkeletalMeshAnimationLayer* const layer =
                playback != nullptr ? playback->Layers().FindSlot(slot) : nullptr;
            if (layer == nullptr || layer->graph != ready.asset) {
                return;
            }

            if (error == ErrorCode::None) {
                (void)component.ApplyLoadedAnimationLayer(layer->path, ready.asset, shared);
                return;
            }

            Log::Warning(
                skeletal_mesh_animation_layer_api::LogSkeletalMeshAnimationLayer,
                "Animation layer {Layer} graph {Asset} failed to load: {Error}",
                skeletal_mesh_animation_layer_api::LayerText(component, layer->path).View(),
                ready.asset, ErrorCodeName(error));
            playback->Layers().NoteFailure({.path = layer->path,
                                            .graph = layer->graph,
                                            .placement = AnimationLayerPlacement::LoadFailed,
                                            .error = error});
            // 옛 레이어를 계속 재생한다. 같은 묶음의 나머지는 이것을 기다리지 않는다.
            playback->Layers().Remove(*layer);
            if (isPostProcess) {
                component.RefreshPostProcessLayerLoads();
                component.PlacePostProcessLayers();
            } else {
                component.RefreshAnimationLayerLoads();
                component.PlaceAnimationLayers();
            }
        });
}

} // namespace rocks
