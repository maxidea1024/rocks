#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Blend/AnimationBlendValidation.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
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

#include "ComponentAssetRead.h"
#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshBlendPlayback.h"

// 단일 재생이 쓰는 클립과 블렌드의 로드다(Docs/Design/EngineRuntime 38.10절 CM7e1, 33.4절).
namespace rocks {

namespace skeletal_mesh_animation_load {

constexpr LogCategory LogSkeletalMeshAnimationLoad{"WorldIntegration.SkeletalMeshAnimationLoad"};

Result<void> ReadClip(ObjectRegistry& registry, ObjectHandle object,
                      AnimationClipShared& out) noexcept {
    return ReadComponentAsset<AnimationClip>(
        registry, object, [&](const AnimationClip& clip) noexcept {
            return ReadComponentAsset<Skeleton>(
                registry, clip.skeleton.Handle(),
                [&](const Skeleton& skeleton) noexcept -> Result<void> {
                    // 재생 bulk를 읽을 outermost Package다(33.5절 — 이미 상주).
                    auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
                    if (!outermost) {
                        return Result<void>::Failure(outermost.Error());
                    }

                    return ReadComponentAsset<Package>(
                        registry, outermost.Value(), [&](const Package& package) noexcept {
                            return ReadAnimationClipData(clip, skeleton, package, out);
                        });
                });
        });
}

Result<void> ReadBlend(ObjectRegistry& registry, ObjectHandle object, AssetId asset,
                       AnimationBlendShared& out) noexcept {
    return ReadComponentAsset<AnimationBlend>(
        registry, object, [&](const AnimationBlend& blend) noexcept {
            AnimationBlendDiagnostic failure;
            auto read =
                ReadAnimationBlendData(registry, registry.OwnerAccess(), blend, out, &failure);
            if (!read) {
                Log::Error(LogSkeletalMeshAnimationLoad,
                           "Animation blend {Asset} could not be read: {Error} ({Issue}, index "
                           "{Index})",
                           asset, ErrorCodeName(read.Error()),
                           AnimationBlendIssueName(failure.issue), failure.index);
            } else if (out.markers.mismatchedSample != NoAnimationBlendSample) {
                Log::Warning(
                    LogSkeletalMeshAnimationLoad,
                    "Animation blend {Asset} sample {Sample} has sync markers in a different "
                    "order from the other samples; it follows the playback position instead",
                    asset, out.markers.mismatchedSample);
            }

            return read;
        });
}

// 만든 사본을 같은 에셋 객체를 읽는 컴포넌트들이 나눠 쓰게 넣는다. 실패하면 Warning을 내고 이
// 컴포넌트만 쓴다.
template <class T>
SharedPtr<const T> Share(const ComponentAssetReady& ready, SharedPtr<T> made) noexcept {
    if (auto added = ready.loader->AddShared(ready, made); !added) {
        Log::Warning(LogSkeletalMeshAnimationLoad,
                     "Animation {Asset} load copy is not shared: {Error}", ready.asset,
                     ErrorCodeName(added.Error()));
    }

    return SharedPtr<const T>(Move(made));
}

// 로드 통지에서 재생 자료를 읽는다(에셋 범위 안 — 33.4절). 오류: 대표 객체가 클립도 블렌드도
// 아니면 TypeMismatch, 읽기 오류, 할당 실패.
Result<SkeletalMeshAnimationSource> ReadSource(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SkeletalMeshAnimationSource>;
    SkeletalMeshAnimationSource source;
    source.clip = ready.loader->FindShared<AnimationClipShared>(ready);
    source.blend = ready.loader->FindShared<AnimationBlendShared>(ready);
    if (!source.IsEmpty()) {
        return ReadResult::Success(Move(source));
    }

    auto clip = SharedPtr<AnimationClipShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!clip) {
        return ReadResult::Failure(clip.Error());
    }

    auto blend = SharedPtr<AnimationBlendShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!blend) {
        return ReadResult::Failure(blend.Error());
    }

    Result<void> read = Result<void>::Success();
    bool isBlend = false;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        isBlend = registry.Resolve<AnimationBlend>(registry.OwnerAccess(), object).IsOk();
        read = isBlend ? ReadBlend(registry, object, ready.asset, *blend.Value())
                       : ReadClip(registry, object, *clip.Value());
    });
    if (!opened || !read) {
        return ReadResult::Failure(opened ? read.Error() : opened.Error());
    }

    if (isBlend) {
        source.blend = Share(ready, Move(blend.Value()));
    } else {
        source.clip = Share(ready, Move(clip.Value()));
    }

    return ReadResult::Success(Move(source));
}

} // namespace skeletal_mesh_animation_load

bool SkeletalMeshComponent::IsClipLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentAnimationAssetSlot);
}

Result<bool> SkeletalMeshComponent::BeginLoadedAnimation(AssetId requested,
                                                         const void* data) noexcept {
    // 늦게 끝난 옛 요청이 새 클립에 옛 사본을 붙이지 않게 지금 참조와 대조한다(ERD64).
    if (!singleNodeActive_ || data == nullptr || requested.IsNull() ||
        currentClip_.asset != requested || currentClip_.objectPath.ByteCount() != 0) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (AnimationSource().Identity() == data) {
        return Result<bool>::Success(true);
    }

    // 옛 사본의 활성 구간 이벤트를 끝낸다(tracker는 한 사본의 이벤트만 쥔다). Ended 처리기가 클립을
    // 바꿨으면 이 사본은 낡았다.
    EndClipEvents(true);
    if (!singleNodeActive_ || currentClip_.asset != requested) {
        // 정상 경합이라 성공(무동작)이다 — 부르는 쪽이 계약 위반 Error를 다시 남기지 않게.
        Log::Warning(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                     "Animation {Asset} copy was dropped because an event handler changed the "
                     "clip while the previous clip ended",
                     requested);
        return Result<bool>::Success(false);
    }

    // 옛 사본으로 진행한 구간의 이벤트는 새 사본의 것이 아니다.
    ++clipChangeSerial_;
    return Result<bool>::Success(true);
}

Result<void>
SkeletalMeshComponent::ApplyLoadedClip(AssetId requested,
                                       SharedPtr<const AnimationClipShared> shared) noexcept {
    auto begun = BeginLoadedAnimation(requested, shared.Get());
    if (!begun || !begun.Value()) {
        return begun ? Result<void>::Success() : Result<void>::Failure(begun.Error());
    }

    ReleaseLoadedAnimation();
    loadedClip_ = Move(shared);
    // 사본 전에 둔 위치를 길이로 자른다(38.10절 CM7e2 — 비동기 로드).
    ClampClipTime();
    RebuildClipBinding();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::ApplyLoadedAnimationBlend(
    AssetId requested, SharedPtr<const AnimationBlendShared> shared) noexcept {
    const bool isSame = shared && AnimationSource().blend == shared;
    auto begun = BeginLoadedAnimation(requested, shared.Get());
    if (!begun || !begun.Value()) {
        return begun ? Result<void>::Success() : Result<void>::Failure(begun.Error());
    }

    if (!isSame) {
        ReleaseLoadedAnimation();
        if (!blendPlayback_) {
            Allocator& allocator = clipLocal_.GetAllocator();
            auto made = UniquePtr<SkeletalMeshBlendPlayback>::TryMake(allocator, allocator);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            blendPlayback_ = Move(made.Value());
        }

        if (auto ready = blendPlayback_->SetData(Move(shared)); !ready) {
            return ready;
        }

        ClampClipTime();
        RestartBlend();
    }

    RebuildClipBinding();
    return Result<void>::Success();
}

void SkeletalMeshComponent::ReleaseLoadedAnimation() noexcept {
    loadedClip_.Reset();
    if (blendPlayback_) {
        blendPlayback_->Release();
    }

    hasClipBinding_ = false;
}

void SkeletalMeshComponent::OnClipReady(const ComponentAssetReady& ready) noexcept {
    // 1) 같은 에셋 객체의 공유 사본을 찾고, 없으면 에셋 범위에서 읽어 넣는다(33.4·33.5절).
    ErrorCode error = ready.error;
    SkeletalMeshAnimationSource source;
    if (error == ErrorCode::None) {
        auto read = skeletal_mesh_animation_load::ReadSource(ready);
        if (read) {
            source = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 읽어 둔 클립이나 블렌드로 계속 재생한다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
#if ROCKS_WITH_EDITOR_DATA
            if (ready.slot == ComponentPreviewBaseClipAssetSlot) {
                if (error == ErrorCode::None) {
                    if (auto applied =
                            component.ApplyLoadedPreviewBaseClip(ready.asset, source.clip);
                        !applied) {
                        error = applied.Error();
                    }
                }

                if (error != ErrorCode::None) {
                    Log::Warning(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                                 "Preview base clip {Asset} failed to load: {Error}", ready.asset,
                                 ErrorCodeName(error));
                    component.FailPreviewBaseLoad();
                }

                return;
            }
#endif

            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(클립 없이 시작 — 33.4절). 클립도 블렌드도 아닌 애니메이션
                // 에셋은 TypeMismatch로 온다(38.10절).
                Log::Warning(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                             "Animation {Asset} failed to load: {Error}", ready.asset,
                             ErrorCodeName(error));
                return;
            }

            auto applied = source.clip
                               ? component.ApplyLoadedClip(ready.asset, source.clip)
                               : component.ApplyLoadedAnimationBlend(ready.asset, source.blend);
            if (!applied) {
                // loader serial이 늦은 통지를 이미 거르므로 계약 위반이거나 할당 실패다(ERD77).
                Log::Error(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                           "Animation {Asset} load copy was rejected: {Error}", ready.asset,
                           ErrorCodeName(applied.Error()));
            }
        });
}

void SkeletalMeshComponent::RequestClipLoad() noexcept {
    if (currentClip_.IsNull()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                         "Animation {Asset} is not loaded: the world has no ComponentAssetLoader "
                         "bound to an AssetManager",
                         currentClip_.asset);
        }

        return;
    }

    if (currentClip_.objectPath.ByteCount() != 0) {
        Log::Warning(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                     "Animation {Asset} is not loaded: sub-object paths are not supported",
                     currentClip_.asset);
        return;
    }

    auto requested = loader->Request(Handle(), ComponentAnimationAssetSlot, currentClip_.asset,
                                     GeneratedType<AnimationAsset>::Id(), &OnClipReady);
    if (!requested) {
        Log::Warning(skeletal_mesh_animation_load::LogSkeletalMeshAnimationLoad,
                     "Animation {Asset} could not be requested: {Error}", currentClip_.asset,
                     ErrorCodeName(requested.Error()));
    }
}

void SkeletalMeshComponent::ReleaseClipLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentAnimationAssetSlot);
    }
}

} // namespace rocks
