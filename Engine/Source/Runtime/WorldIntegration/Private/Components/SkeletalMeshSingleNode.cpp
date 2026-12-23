#include <Base/Compiler.h>
#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/ClipBindingWarning.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationClipShared.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshSingleNode{"WorldIntegration.SkeletalMeshSingleNode"};

// 로드 통지에서 클립 공유 사본을 읽는다(에셋 범위 안 — 33.4절). 오류: 대표 객체가 AnimationClip이
// 아님(TypeMismatch), 스켈레톤·패키지 열기 오류, 읽기 오류. 공유 값 넣기 실패는 Warning 뒤 읽은
// 사본을 돌려준다.
Result<SharedPtr<const AnimationClipShared>>
ReadSharedAnimationClip(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const AnimationClipShared>>;
    auto made = SharedPtr<AnimationClipShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    ErrorCode error = ErrorCode::None;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        const auto access = registry.OwnerAccess();
        auto clip = registry.Resolve<AnimationClip>(access, object);
        if (!clip) {
            error = clip.Error();
            return;
        }

        auto clipValue = clip.Value().Get();
        if (!clipValue) {
            error = clipValue.Error();
            return;
        }

        auto skeleton = registry.Resolve<Skeleton>(access, clipValue.Value()->skeleton.Handle());
        if (!skeleton) {
            error = skeleton.Error();
            return;
        }

        auto skeletonValue = skeleton.Value().Get();
        if (!skeletonValue) {
            error = skeletonValue.Error();
            return;
        }

        // 재생 bulk를 읽을 outermost Package다(33.5절 — 이미 상주).
        auto outermost = registry.GetOutermost(access, object);
        if (!outermost) {
            error = outermost.Error();
            return;
        }

        auto package = registry.Resolve<Package>(access, outermost.Value());
        if (!package) {
            error = package.Error();
            return;
        }

        auto packageValue = package.Value().Get();
        if (!packageValue) {
            error = packageValue.Error();
            return;
        }

        if (auto read = ReadAnimationClipShared(*clipValue.Value(), *skeletonValue.Value(),
                                                *packageValue.Value(), *made.Value());
            !read) {
            error = read.Error();
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        return ReadResult::Failure(error);
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} load copy is not shared: {Error}", ready.asset,
                     ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const AnimationClipShared>(Move(made.Value())));
}

} // namespace

Result<void> ReadAnimationClipShared(const AnimationClip& clip, const Skeleton& skeleton,
                                     const Package& package, AnimationClipShared& out) noexcept {
    if (auto validated = ValidateCookedAnimationClip(clip, package, skeleton, out.playback);
        !validated) {
        return validated;
    }

    if (auto copied = out.events.TryAppend(clip.events.View()); !copied) {
        return copied;
    }

    if (auto copied = out.skeletonReference.TryAppend(skeleton.bones.referencePose.View());
        !copied) {
        return copied;
    }

    // 클립 retargetSource 이름의 pose만 둔다(binding이 이름으로 찾는다 — 없으면 binding 경고).
    if (!clip.retargetSource.IsNone()) {
        for (const NamedReferencePose& named : skeleton.retargetSources) {
            if (named.name != clip.retargetSource) {
                continue;
            }

            NamedReferencePose copy(out.retargetSources.GetAllocator());
            copy.name = named.name;
            if (auto copied = copy.pose.TryAppend(named.pose.View()); !copied) {
                return copied;
            }

            if (auto pushed = out.retargetSources.TryPushBack(Move(copy)); !pushed) {
                return pushed;
            }

            break;
        }
    }

    out.playLength = static_cast<float>(out.playback.Length());
    out.rateScale = clip.rateScale;
    out.interpolation = clip.interpolation;
    out.rootMotion = clip.rootMotion;
    out.additive = clip.additive.type != AdditiveType::None;
    out.skeleton = skeleton.Id();
    out.retargetSource = clip.retargetSource;
    return Result<void>::Success();
}

void SkeletalMeshComponent::SetAnimationMode(rocks::AnimationMode mode) noexcept {
    if (!enableAnimation_) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "SetAnimationMode: animation is disabled on skinned mesh {Mesh}",
                     GetSkinnedAsset().asset);
        return;
    }

    if (animationMode_ == mode) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignAnimationMode, mode);
    RefreshSingleNode();
}

void SkeletalMeshComponent::SetEnableAnimation(bool value) noexcept {
    if (enableAnimation_ == value) {
        return;
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkeletalMeshComponent::AssignEnableAnimation, value);
    RefreshSingleNode();
    // 꺼진 동안 편집한 시작 값을 지금 맞춘다.
    ApplyEditedStartValues();
}

bool SkeletalMeshComponent::IsClipLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentAnimationAssetSlot);
}

Result<void>
SkeletalMeshComponent::ApplyLoadedClip(AssetId requested,
                                       SharedPtr<const AnimationClipShared> shared) noexcept {
    // 늦게 끝난 옛 요청이 새 클립에 옛 사본을 붙이지 않게 지금 참조와 대조한다(ERD64).
    if (!singleNodeActive_ || !shared || requested.IsNull() || currentClip_.asset != requested ||
        currentClip_.objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    // 옛 사본의 활성 구간 이벤트를 끝낸다(tracker는 한 사본의 이벤트만 쥔다). Ended 처리기가 클립을
    // 바꿨으면 이 사본은 낡았다.
    if (loadedClip_ != shared) {
        EndClipEvents(true);
        if (!singleNodeActive_ || currentClip_.asset != requested) {
            // 정상 경합이라 성공(무동작)이다 — 부르는 쪽이 계약 위반 Error를 다시 남기지 않게.
            Log::Warning(LogSkeletalMeshSingleNode,
                         "Animation {Asset} copy was dropped because an event handler changed the "
                         "clip while the previous clip ended",
                         requested);
            return Result<void>::Success();
        }
    }

    loadedClip_ = Move(shared);
    // 사본 전에 둔 위치를 길이로 자른다(38.10절 CM7e2 — 비동기 로드).
    ClampClipTime();
    RebuildClipBinding();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::OnRegister() noexcept {
    if (auto registered = SkinnedMeshComponent::OnRegister(); !registered) {
        return registered;
    }

    if (WantsSingleNode() && !singleNodeActive_) {
        StartSingleNode();
    }

    // physics asset body override를 요청한다(9.9.12절 PH9e13b — 물리 상태 만들기 전).
    SyncBodyOverrides();
    // 천 시작 항목의 선행(같은 Component 주 Tick)과 앞 루트 본 행렬이다(13.3.3절·13.3.11절).
    RegisterClothTickPrerequisite();
    clothRecreateWaits_ = false;
    prevRootBoneMatrix_ = RootBoneWorldMatrix();
    // 천 인스턴스를 만든다(UE SMC:1073–1074 — 13.3.11절).
    RecreateClothingActorsForLifetime();
    return Result<void>::Success();
}

void SkeletalMeshComponent::OnUnregister() noexcept {
    // UE OnUnregister → UninitializeAnimation(AnimInstance.cpp:481–503): 활성 구간마다 끝을 낸다.
    // World 철거 중(TearingDown·Destroyed)에는 처리기를 부르지 않고 비운다(Rocks).
    if (singleNodeActive_) {
        const bool tearingDown = !HasWorld() || GetWorld().State() == WorldState::TearingDown ||
                                 GetWorld().State() == WorldState::Destroyed;
        StopSingleNode(!tearingDown);
    }

    ReleaseBodyOverrides();
    // 천 인스턴스는 기반 해제 전에 지운다(UE SMC:1105–1106).
    ReleaseAllClothingResources();
    SkinnedMeshComponent::OnUnregister();
}

void SkeletalMeshComponent::OnSkinnedMeshChanged() noexcept {
    RebuildClipBinding();
    // per-poly 대체 재질(슬롯 0)이 새 메시 값을 따른다(곧 물리 상태를 다시 만든다 — PhysicsModule
    // 9.9.1절 PH9e2b2). 새 메시의 원천 없음은 다시 알린다(이유가 다를 수 있다).
    UpdateBodyMaterialValue();
    perPolyUnavailableReported_ = false;
    // 메시 physics asset이 바뀌었을 수 있다(body override 요청 — 9.9.12절 PH9e13b).
    SyncBodyOverrides();
    // 천은 새 사본으로 다시 만든다(UE SetSkeletalMesh — 13.3.11절). 옛 인스턴스는 옛 사본을 들고
    // 있어 사본 교체 뒤에 지워도 된다(13.3.5절). 등록 전이면 등록이 만든다.
    if (IsRegistered()) {
        RecreateClothingActorsForLifetime();
    } else {
        ReleaseAllClothingResources();
    }
}

void SkeletalMeshComponent::OnClipReady(const ComponentAssetReady& ready) noexcept {
    // 1) 같은 클립 객체의 공유 사본을 찾고, 없으면 에셋 범위에서 읽어 넣는다(33.4·33.5절).
    ErrorCode error = ready.error;
    SharedPtr<const AnimationClipShared> shared;
    if (error == ErrorCode::None) {
        shared = ready.loader->FindShared<AnimationClipShared>(ready);
        if (!shared) {
            auto read = ReadSharedAnimationClip(ready);
            if (read) {
                shared = Move(read.Value());
            } else {
                error = read.Error();
            }
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(클립 없이 시작 — 33.4절). AnimationClip이 아닌 애니메이션
                // 에셋은 TypeMismatch로 온다(단일 클립 모드는 클립만 — 38.10절).
                Log::Warning(LogSkeletalMeshSingleNode, "Animation {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                return;
            }

            if (auto applied = component.ApplyLoadedClip(ready.asset, shared); !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 계약 위반이다(ERD77).
                Log::Error(LogSkeletalMeshSingleNode,
                           "Animation {Asset} load copy was rejected: {Error}", ready.asset,
                           ErrorCodeName(applied.Error()));
            }
        });
}

bool SkeletalMeshComponent::WantsSingleNode() const noexcept {
    return enableAnimation_ && animationMode_ == rocks::AnimationMode::AnimationSingleNode;
}

void SkeletalMeshComponent::RefreshSingleNode() noexcept {
    // 해제·다른 모드면 끝낸다. enableAnimation을 끄는 것은 끝내지 않는다(상태 유지 — UE
    // SetEnableAnimation은 표지만 내리고, 다시 켜면 InitAnim(false)가 지금 클립·시간을 옮긴다).
    if (!IsRegistered() || animationMode_ != rocks::AnimationMode::AnimationSingleNode) {
        if (singleNodeActive_) {
            // Ended 처리기가 모드를 단일 노드로 되돌렸으면(그때는 아직 활성이라 무동작) 다시
            // 시작한다.
            RestartSingleNode();
        }

        return;
    }

    if (WantsSingleNode() && !singleNodeActive_) {
        StartSingleNode();
    }
}

void SkeletalMeshComponent::OnSkinnedAssetReferenceChanged() noexcept {
    // UE SetSkeletalMesh(다른 메시): ClearMorphTargets(:3568) 뒤 InitAnim(true)(:3574–3577) —
    // 새 single node instance가 저장 값(AnimationData.Initialize)으로 다시 시작한다.
    // 애니메이션이 꺼져 있으면 instance를 유지한다(UE는 bEnableAnimation일 때만 InitAnim(true) —
    // :3574–3583). 바뀐 메시 사본이 오면 binding만 다시 만든다.
    ClearMorphTargets();
    if (singleNodeActive_ && enableAnimation_) {
        RestartSingleNode();
    }
}

void SkeletalMeshComponent::RestartSingleNode() noexcept {
    StopSingleNode(true);
    if (IsRegistered() && WantsSingleNode() && !singleNodeActive_) {
        StartSingleNode();
    }
}

void SkeletalMeshComponent::OnAnimationFieldAssigned() noexcept {
    MarkRenderStateDirtyIfPresent();
    DeferEditEffect(EditEffect::Rebuild);
}

void SkeletalMeshComponent::OnStartValueAssigned() noexcept {
    startValuesWait_ = true;
    DeferEditEffect(EditEffect::Rebuild);
}

void SkeletalMeshComponent::OnInitialPositionAssigned() noexcept {
    initialPositionWaits_ = true;
    DeferEditEffect(EditEffect::Rebuild);
}

void SkeletalMeshComponent::OnClothFieldAssigned() noexcept {
    clothRecreateWaits_ = true;
    DeferEditEffect(EditEffect::Rebuild);
}

void SkeletalMeshComponent::ApplyEditEffects(uint8 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) == 0) {
        SkinnedMeshComponent::ApplyEditEffects(effects);
        return;
    }

    // 다시 만드는 body가 per-poly 대체 재질을 쓰게 먼저 정한다.
    UpdateBodyMaterialValue();
    SkinnedMeshComponent::ApplyEditEffects(effects);
    RefreshSingleNode();
    ApplyEditedStartValues();
    if (clothRecreateWaits_) {
        clothRecreateWaits_ = false;
        if (IsRegistered()) {
            RecreateClothingActorsForLifetime();
        }
    }
}

void SkeletalMeshComponent::ApplyEditedStartValues() noexcept {
    if (!singleNodeActive_) {
        // 다음 시작이 저장 값을 읽는다.
        startValuesWait_ = false;
        initialPositionWaits_ = false;
        return;
    }

    if (!enableAnimation_) {
        // 멈춘 단일 노드는 다시 켤 때 맞춘다.
        return;
    }

    if (startValuesWait_) {
        // UE는 편집마다 컴포넌트를 다시 등록하고 InitAnim(true)가 저장 값으로 다시 시작한다. 클립이
        // 그대로면 이미 읽은 사본을 바로 붙인다(로드를 기다리는 동안 참조 pose를 보이지 않게).
        const SharedPtr<const AnimationClipShared> kept =
            currentClip_ == animationToPlay_ ? loadedClip_ : SharedPtr<const AnimationClipShared>{};
        RestartSingleNode();
        if (kept && singleNodeActive_ && !loadedClip_ && currentClip_ == animationToPlay_) {
            if (auto applied = ApplyLoadedClip(currentClip_.asset, kept); !applied) {
                Log::Warning(LogSkeletalMeshSingleNode,
                             "Animation {Asset} could not restart with its loaded copy: {Error}",
                             currentClip_.asset, ErrorCodeName(applied.Error()));
            }
        }

        return;
    }

    if (initialPositionWaits_) {
        // UE PostEditChangeProperty의 SetPosition(SavedPosition, false)이다(:1601).
        initialPositionWaits_ = false;
        clipTime_ = initialPosition_;
        ClampClipTime();
        if (LeaderPoseComponent().IsNull()) {
            EvaluateSingleNodePose();
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkeletalMeshComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<SkeletalMeshComponent>;
    if (field == Type::NotifyId<&SkeletalMeshComponent::initialPosition_>()) {
        // UE FSingleAnimationPlayData::ValidatePosition: [0, 클립 길이]다. 길이를 아직 모르면 붙을
        // 때 실행 위치를 자른다.
        float limit = math::Max(initialPosition_, 0.0f);
        if (animationToPlay_.IsNull()) {
            limit = 0.0f;
        } else if (loadedClip_ && currentClip_ == animationToPlay_) {
            limit = loadedClip_->playLength;
        }

        return AssignInitialPosition(math::Clamp(initialPosition_, 0.0f, limit));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::globalAnimRateScale_>()) {
        return AssignGlobalAnimRateScale(math::Max(globalAnimRateScale_, 0.0f));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::clothVelocityScale_>()) {
        return AssignClothVelocityScale(math::Clamp(clothVelocityScale_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&SkeletalMeshComponent::clothGeometryScale_>()) {
        return AssignClothGeometryScale(math::Clamp(clothGeometryScale_, 0.0f, MaxClothScale));
    }

    return SkinnedMeshComponent::SettleEditedField(field);
}
#endif

void SkeletalMeshComponent::StartSingleNode() noexcept {
    singleNodeActive_ = true;
    // 저장 값으로 시작하므로 편집한 시작 값도 함께 들어간다.
    startValuesWait_ = false;
    initialPositionWaits_ = false;
    // UE FSingleAnimationPlayData::Initialize: SetAnimationAsset(AnimToPlay)(위치 0) 뒤
    // SetPosition(SavedPosition, 이벤트 없음)·SetPlayRate·SetPlaying·SetLooping.
    clipTime_ = initialPosition_;
    clipPlayRate_ = initialPlayRate_;
    clipPlaying_ = initialPlaying_;
    clipLooping_ = initialLooping_;
    ++clipChangeSerial_;
    if (auto assigned = currentClip_.TryAssign(animationToPlay_); !assigned) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} could not be selected for single-node playback: {Error}",
                     animationToPlay_.asset, ErrorCodeName(assigned.Error()));
        return;
    }

    RequestClipLoad();
}

void SkeletalMeshComponent::StopSingleNode(bool broadcastEnded) noexcept {
    // UE ClearAnimScriptInstance → UninitializeAnimation → EndNotifyStates(사본을 놓기 전). 끝나는
    // 인스턴스에 Ended 처리기가 한 변경(클립 바꿈)은 이어서 버린다.
    const uint32 serial = clipChangeSerial_;
    EndClipEvents(broadcastEnded);
    if (serial != clipChangeSerial_) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Clip changes made by event handlers while single-node playback stops on "
                     "skinned mesh {Mesh} are discarded",
                     GetSkinnedAsset().asset);
    }

    ++clipChangeSerial_;
    singleNodeActive_ = false;
    ReleaseClipLoad();
    loadedClip_.Reset();
    hasClipBinding_ = false;
    clipCurves_.Clear();
    clipTime_ = 0.0f;
    clipPlaying_ = false;
    // 빈 경로라 할당하지 않아 실패하지 않는다.
    (void)currentClip_.TryAssign(AssetId{}, StringView{});
    // 그래프 모드(뒤 단계)는 참조 pose다(38.10절).
    RestoreReferencePose();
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
            Log::Warning(LogSkeletalMeshSingleNode,
                         "Animation {Asset} is not loaded: the world has no ComponentAssetLoader "
                         "bound to an AssetManager",
                         currentClip_.asset);
        }

        return;
    }

    if (currentClip_.objectPath.ByteCount() != 0) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} is not loaded: sub-object paths are not supported",
                     currentClip_.asset);
        return;
    }

    auto requested = loader->Request(Handle(), ComponentAnimationAssetSlot, currentClip_.asset,
                                     GeneratedType<AnimationAsset>::Id(), &OnClipReady);
    if (!requested) {
        Log::Warning(LogSkeletalMeshSingleNode, "Animation {Asset} could not be requested: {Error}",
                     currentClip_.asset, ErrorCodeName(requested.Error()));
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

void SkeletalMeshComponent::RebuildClipBinding() noexcept {
    hasClipBinding_ = false;
    clipRequiredLod_ = NoClipRequiredLod;
    clipCurves_.Clear();
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr || !loadedClip_) {
        return;
    }

    const AnimationClipShared& clip = *loadedClip_;
    if (clip.additive) {
        // UE SetAnimationAsset Warning — cooked 단일 노드는 가산 클립을 참조 pose로 둔다.
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} is additive; single-node playback shows the reference pose",
                     currentClip_.asset);
        return;
    }

    if (clip.skeleton.IsNull() || clip.skeleton != mesh->skeleton) {
        Log::Warning(
            LogSkeletalMeshSingleNode,
            "Animation {Asset} skeleton does not match skinned mesh {Mesh} skeleton; it is "
            "not played",
            currentClip_.asset, GetSkinnedAsset().asset);
        return;
    }

    auto built =
        BuildClipBinding(mesh->bones, clip.skeletonReference.View(), clip.retargetSources.View(),
                         clip.playback, clip.retargetSource, clipBinding_, clipBindingReport_);
    if (!built) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} could not be bound to skinned mesh {Mesh}: {Error}",
                     currentClip_.asset, GetSkinnedAsset().asset, ErrorCodeName(built.Error()));
        return;
    }

    for (const ClipBindingWarning& warning : clipBindingReport_.warnings) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} binding: {Warning} (bone {Bone})", currentClip_.asset,
                     ClipBindingWarningName(warning.kind), warning.index);
    }

    // 평가 버퍼: local은 기준 local로 시작한다(평가 목록 밖 칸 — 3.5절 칸 계약), 모든 본 목록,
    // 커브 값 칸과 커브 묶음 용량(프레임마다 할당하지 않게).
    const PoseSkeleton& bones = mesh->bones;
    const Span<const Transform3f> reference = bones.ReferenceLocal();
    clipLocal_.Clear();
    clipAllBones_.Clear();
    clipCurveValues_.Clear();
    if (!clipLocal_.TryAppend(reference) || !clipAllBones_.TryResize(bones.BoneCount()) ||
        !clipCurveValues_.TryResize(clip.playback.curves.Size()) ||
        !clipCurves_.TryReserve(static_cast<uint32>(clip.playback.curves.Size()))) {
        Log::Warning(LogSkeletalMeshSingleNode,
                     "Animation {Asset} evaluation buffers could not be allocated",
                     currentClip_.asset);
        return;
    }

    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        clipAllBones_[bone] = static_cast<uint16>(bone);
    }

    hasClipBinding_ = true;
    // UE InitAnim(:1199–1219): bTickAnimationOnSkeletalMeshInit(기본 참)이면 바로 진행 0으로
    // 평가한다. useRefPoseOnInitAnim이면 참조 pose로 두고 다음 Tick부터 평가한다.
    if (singleNodeActive_ && enableAnimation_ && !useRefPoseOnInitAnim_ &&
        LeaderPoseComponent().IsNull()) {
        EvaluateSingleNodePose();
    }
}

} // namespace rocks
