#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

namespace {

constexpr LogCategory LogSkinnedMeshLeaderPose{"WorldIntegration.SkinnedMeshLeaderPose"};

// UE FVector::IsUniform 기본 허용 오차(KINDA_SMALL_NUMBER)다.
constexpr double LeaderBoundsUniformScaleTolerance = 1.0e-4;

bool IsUniformLeaderBoundsScale(const Vec3d& scale) noexcept {
    return math::Abs(scale.x - scale.y) <= LeaderBoundsUniformScaleTolerance &&
           math::Abs(scale.y - scale.z) <= LeaderBoundsUniformScaleTolerance;
}

} // namespace

Result<void> SkinnedMeshComponent::SetLeaderPoseComponent(ObjectHandle leader, bool forceUpdate,
                                                          bool followerShouldTickPose) noexcept {
    // UE :3180–3295. 같은 leader면 아무것도 하지 않는다(:3181).
    if (!forceUpdate && leader == leader_) {
        return Result<void>::Success();
    }

    if (!HasWorld()) {
        return component_checks::Invalid();
    }

    World& world = GetWorld();
    ObjectHandle top;
    if (!leader.IsNull()) {
        auto found = FindTopLeader(leader);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        top = found.Value();
        // 새 leader 목록에 먼저 더한다(실패면 상태 그대로).
        const ObjectHandle self = Handle();
        auto added =
            world.With<SkinnedMeshComponent>(top, [self](SkinnedMeshComponent& component) noexcept {
                return component.AddFollower(self);
            });
        if (!added) {
            return added;
        }
    }

    // 옛 leader에서 빠지고 Tick 간선을 뗀다(출처가 Framework라 부착 간선과 섞이지 않는다).
    const ObjectHandle old = leader_;
    if (!old.IsNull() && old != top) {
        const ObjectHandle self = Handle();
        (void)world.With<SkinnedMeshComponent>(
            old,
            [self](SkinnedMeshComponent& component) noexcept { component.RemoveFollower(self); });
        (void)world.RemoveTickPrerequisite(TickPoint{Handle()}, TickPoint{old},
                                           TickEdgeSource::Framework);
    }

    leader_ = top;
    followerShouldTickPose_ = followerShouldTickPose;
    ApplyLeaderChange();
    if (top.IsNull() || followers_.IsEmpty()) {
        OnLeaderPoseSettled();
        return Result<void>::Success();
    }

    // 자기 follower를 새 leader로 옮긴다(UE :3271–3291 — follower 사슬은 두지 않는다).
    Array<ObjectHandle> moved = Move(followers_);
    followers_.Clear();
    for (const ObjectHandle follower : moved) {
        (void)world.RemoveTickPrerequisite(TickPoint{follower}, TickPoint{Handle()},
                                           TickEdgeSource::Framework);
        auto rerouted = world.With<SkinnedMeshComponent>(
            follower, [top](SkinnedMeshComponent& component) noexcept {
                component.leader_ = ObjectHandle{};
                auto linked =
                    component.SetLeaderPoseComponent(top, false, component.followerShouldTickPose_);
                if (!linked) {
                    // 옛 leader 상태를 남기지 않고 자기 pose로 돌아간다.
                    component.DetachFromLeader(false);
                }

                return linked;
            });
        if (!rerouted) {
            Log::Warning(LogSkinnedMeshLeaderPose,
                         "Skinned mesh {Asset} could not move a follower to its new leader: "
                         "{Error}",
                         skinnedAsset_.asset, ErrorCodeName(rerouted.Error()));
        }
    }

    OnLeaderPoseSettled();
    return Result<void>::Success();
}

Result<ObjectHandle> SkinnedMeshComponent::FindTopLeader(ObjectHandle leader) const noexcept {
    World& world = GetWorld();
    ObjectHandle candidate = leader;
    for (uint32 step = 0; step < MaxLeaderPoseChain; ++step) {
        // 자기 자신으로 돌아오면 고리다(UE :3194–3215 ensure — Rocks는 거부).
        if (candidate == Handle()) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        auto next = world.With<SkinnedMeshComponent>(
            candidate, [](SkinnedMeshComponent& component) noexcept { return component.leader_; });
        if (!next) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        if (next.Value().IsNull()) {
            return Result<ObjectHandle>::Success(candidate);
        }

        candidate = next.Value();
    }

    // follower는 늘 가장 위 leader에 붙으므로 긴 사슬은 장부 손상이다.
    Log::Error(LogSkinnedMeshLeaderPose,
               "Skinned mesh {Asset} leader pose chain is longer than {Limit} steps",
               skinnedAsset_.asset, MaxLeaderPoseChain);
    return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
}

Result<void> SkinnedMeshComponent::AddFollower(ObjectHandle follower) noexcept {
    // 사라진 follower를 정리한다(UE는 weak pointer 배열을 그대로 둔다 — Rocks는 목록을 짧게 둔다).
    World& world = GetWorld();
    for (usize index = followers_.Size(); index > 0; --index) {
        const ObjectHandle existing = followers_[index - 1];
        const bool alive =
            existing == follower ||
            world.With<SkinnedMeshComponent>(existing, [](SkinnedMeshComponent&) noexcept {})
                .IsOk();
        if (!alive) {
            (void)followers_.TryRemoveAt(index - 1);
        }
    }

    if (followers_.Contains(follower)) {
        return Result<void>::Success();
    }

    return followers_.TryPushBack(follower);
}

void SkinnedMeshComponent::RemoveFollower(ObjectHandle follower) noexcept {
    for (usize index = 0; index < followers_.Size(); ++index) {
        if (followers_[index] == follower) {
            (void)followers_.TryRemoveAt(index);
            ++followerRevision_;
            return;
        }
    }
}

Result<void>
SkinnedMeshComponent::AppendFollowerRequiredBones(Array<uint16>& bones) const noexcept {
    for (const ObjectHandle follower : followers_) {
        ErrorCode error = ErrorCode::None;
        // 사라진 follower는 건너뛴다.
        (void)GetWorld().With<SkinnedMeshComponent>(
            follower, [&](SkinnedMeshComponent& component) noexcept {
                if (auto appended = component.AppendRequiredBonesForLeader(bones); !appended) {
                    error = appended.Error();
                }
            });
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }
    }

    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::AppendFollowerDrawnBones(Array<uint16>& bones) const noexcept {
    for (const ObjectHandle follower : followers_) {
        ErrorCode error = ErrorCode::None;
        // 사라진 follower는 건너뛴다.
        (void)GetWorld().With<SkinnedMeshComponent>(
            follower, [&](SkinnedMeshComponent& component) noexcept {
                if (component.NumLods() == 0) {
                    return;
                }

                // LOD 번호를 leader와 견주지 않는다. 메시가 다르면 같은 번호의 LOD도 뺀 본이
                // 다르다.
                const int32 lod = component.RenderLod();
                const Span<const int32> leaderBones = component.LeaderBoneMap();
                for (const uint16 bone : component.loaded_->lods[static_cast<usize>(lod)].boneMap) {
                    const int32 mapped = bone < leaderBones.Size() ? leaderBones[bone] : -1;
                    if (mapped < 0) {
                        continue;
                    }

                    if (auto pushed = bones.TryPushBack(static_cast<uint16>(mapped)); !pushed) {
                        error = pushed.Error();
                        return;
                    }
                }
            });
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }
    }

    return Result<void>::Success();
}

void SkinnedMeshComponent::ApplyLeaderChange() noexcept {
    leaderBoneMap_.Clear();
    followerVisibility_.Clear();
    isMeasuredForLeader_ = false;
    if (leader_.IsNull()) {
        // 끊어도 물리 상태를 다시 만든다(UE :3269 RecreatePhysicsState).
        DetachFromLeader(false);
        RecreateLeaderPhysics();
        return;
    }

    // leader Tick 뒤에 이 Tick이 돈다(UE PrimaryComponentTick.AddPrerequisite). 고리면 World가
    // Warning 뒤 걸지 않는다(자동 출처).
    if (auto linked = GetWorld().AddTickPrerequisite(TickPoint{Handle()}, TickPoint{leader_},
                                                     TickEdgeSource::Framework);
        !linked) {
        Log::Warning(LogSkinnedMeshLeaderPose,
                     "Skinned mesh {Asset} tick could not follow its leader: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(linked.Error()));
    }

    OnLeaderPoseChanged();

    if (!SyncWithLeaderHandle()) {
        RecreateLeaderPhysics();
        return;
    }

    MarkSkinningDirty();
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
    RecreateLeaderPhysics();
}

bool SkinnedMeshComponent::SyncWithLeaderHandle() noexcept {
    auto synced =
        HasWorld()
            ? GetWorld().With<SkinnedMeshComponent>(leader_,
                                                    [&](SkinnedMeshComponent& leader) noexcept {
                                                        SyncWithLeader(leader);
                                                        ++leader.followerRevision_;
                                                    })
            : Result<void>::Failure(ErrorCode::StaleHandle);
    if (!synced) {
        DetachFromLeader(true);
        return false;
    }

    return true;
}

void SkinnedMeshComponent::RecreateLeaderPhysics() noexcept {
    if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics); !recreated) {
        Log::Warning(LogSkinnedMeshLeaderPose,
                     "Skinned mesh {Asset} physics state was not recreated: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(recreated.Error()));
    }
}

void SkinnedMeshComponent::SyncWithLeader(const SkinnedMeshComponent& leader) noexcept {
    RebuildLeaderBoneMap(leader);
    CopyLeaderPose(leader);
    (void)UpdateLodStatusInternal(leader.PredictedLod(), true);
}

void SkinnedMeshComponent::RebuildLeaderBoneMap(const SkinnedMeshComponent& leader) noexcept {
    leaderBoneMap_.Clear();
    followerVisibility_.Clear();
    if (!loaded_) {
        return;
    }

    const PoseSkeleton& bones = loaded_->bones;
    if (!leaderBoneMap_.TryResize(bones.BoneCount()) ||
        !followerVisibility_.TryResize(bones.RawBoneCount())) {
        // 표 없이 두면 모든 본이 참조 pose다(질의·skinning이 길이를 본다).
        Log::Warning(LogSkinnedMeshLeaderPose,
                     "Skinned mesh {Asset} leader bone map could not be allocated",
                     skinnedAsset_.asset);
        leaderBoneMap_.Clear();
        followerVisibility_.Clear();
        return;
    }

    for (int32& mapped : leaderBoneMap_) {
        mapped = -1;
    }

    for (BoneVisibility& state : followerVisibility_) {
        state = BoneVisibility::Visible;
    }

    const SkinnedMeshShared* source = leader.loaded_.Get();
    if (source == nullptr) {
        return;
    }

    // 같은 공유 값이면 항등이다(UE UpdateLeaderBoneMap — 같은 에셋).
    if (source == loaded_.Get()) {
        for (usize bone = 0; bone < leaderBoneMap_.Size(); ++bone) {
            leaderBoneMap_[bone] = static_cast<int32>(bone);
        }

        return;
    }

    // 이름은 같은 이름 pool일 때만 비교할 수 있다(한 AssetManager의 registry).
    if (source->names != loaded_->names) {
        Log::Warning(LogSkinnedMeshLeaderPose,
                     "Skinned mesh {Asset} and its leader use different name pools; no bone "
                     "follows the leader",
                     skinnedAsset_.asset);
        return;
    }

    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        leaderBoneMap_[bone] = source->bones.FindBone(bones.BoneName(bone));
    }
}

void SkinnedMeshComponent::CopyLeaderPose(const SkinnedMeshComponent& leader) noexcept {
    if (!loaded_ || componentSpace_.Size() != loaded_->bones.BoneCount()) {
        return;
    }

    const PoseSkeleton& bones = loaded_->bones;
    const Span<const Transform3f> referenceLocal = bones.ReferenceLocal();
    const Span<const Transform3f> source = leader.componentSpace_.View();
    const Span<const BoneVisibility> sourceVisibility =
        leader.loaded_ ? leader.boneVisibility_.View() : Span<const BoneVisibility>{};
    const bool mapped = leaderBoneMap_.Size() == componentSpace_.Size();
    // 부모 번호가 자식보다 작아 한 번 훑으면 부모 결과가 먼저 있다.
    for (uint32 bone = 0; bone < componentSpace_.Size(); ++bone) {
        const int32 leaderBone = mapped ? leaderBoneMap_[bone] : -1;
        const bool inLeader = leaderBone >= 0 && static_cast<usize>(leaderBone) < source.Size();
        const int32 parent = bones.ParentIndex(bone);
        if (inLeader) {
            componentSpace_[bone] = source[static_cast<usize>(leaderBone)];
        } else {
            // UE SkeletalRender leader else 분기: 참조 local을 부모 결과에 이어 붙인다.
            componentSpace_[bone] =
                parent < 0 ? referenceLocal[bone]
                           : Transform3f::MultiplyDiscardShear(
                                 referenceLocal[bone], componentSpace_[static_cast<usize>(parent)]);
        }

        if (bone >= followerVisibility_.Size()) {
            continue;
        }

        if (inLeader) {
            followerVisibility_[bone] = static_cast<usize>(leaderBone) < sourceVisibility.Size()
                                            ? sourceVisibility[static_cast<usize>(leaderBone)]
                                            : BoneVisibility::Visible;
        } else {
            followerVisibility_[bone] =
                parent < 0 ||
                        followerVisibility_[static_cast<usize>(parent)] == BoneVisibility::Visible
                    ? BoneVisibility::Visible
                    : BoneVisibility::HiddenByParent;
        }
    }

    copiedPoseRevision_ = leader.poseRevision_;
}

void SkinnedMeshComponent::FollowChangedPose(const SkinnedMeshComponent& leader) noexcept {
    if (copiedPoseRevision_ == leader.poseRevision_) {
        return;
    }

    // 마지막으로 복사한 뒤에 버린 움직임이 있으면 여기서도 버린다.
    const bool discardsMotion = leader.discardedRevision_ > copiedPoseRevision_;
    CopyLeaderPose(leader);
    MarkSkinningDirty();
    if (discardsMotion) {
        DiscardPoseMotion();
    }
}

bool SkinnedMeshComponent::RefreshesFollowerSkinning() const noexcept {
    return IsPoseVisible() || visibilityBasedPoseTick_ ==
                                  rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones;
}

void SkinnedMeshComponent::RefreshFollowerPose() noexcept {
    if (leader_.IsNull()) {
        return;
    }

    auto copied =
        HasWorld() ? GetWorld().With<SkinnedMeshComponent>(
                         leader_,
                         [&](SkinnedMeshComponent& leader) noexcept { FollowChangedPose(leader); })
                   : Result<void>::Failure(ErrorCode::StaleHandle);
    if (!copied) {
        DetachFromLeader(true);
    }
}

void SkinnedMeshComponent::DetachFromLeader(bool vanished) noexcept {
    const ObjectHandle old = leader_;
    leader_ = ObjectHandle{};
    leaderBoneMap_.Clear();
    followerVisibility_.Clear();
    if (HasWorld() && !old.IsNull()) {
        (void)GetWorld().RemoveTickPrerequisite(TickPoint{Handle()}, TickPoint{old},
                                                TickEdgeSource::Framework);
    }

    if (vanished) {
        Log::Warning(LogSkinnedMeshLeaderPose,
                     "Skinned mesh {Asset} lost its leader pose component and returns to the "
                     "reference pose",
                     skinnedAsset_.asset);
    }

    // 참조 pose·자기 숨김·자기 LOD로 돌아간다(UE AllocateTransformData 뒤 자기 pose).
    if (loaded_) {
        const Span<const Transform3f> reference = loaded_->bones.ReferenceComponent();
        if (reference.Size() == componentSpace_.Size()) {
            for (usize bone = 0; bone < reference.Size(); ++bone) {
                componentSpace_[bone] = reference[bone];
            }
        }
    }

    (void)UpdateLodStatus();
    MarkSkinningDirty();
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
    OnLeaderPoseChanged();
}

SkinnedMeshComponent::RenderedView SkinnedMeshComponent::TakeRenderedView() noexcept {
    RenderedView view;
    view.isDrawn = IsPoseVisible() && (IsVisible() || CastsHiddenShadow());
    view.isMeasured = isScreenSizeMeasured_;
    view.isSeen = isSeen_;
    view.screenSize = isSeen_ ? renderedScreenSize_ : 0.0f;
    view.lod = PredictedLod();
    isSeen_ = false;
    takesRenderedViews_ = true;
    for (const ObjectHandle follower : followers_) {
        (void)GetWorld().With<SkinnedMeshComponent>(
            follower, [&view](SkinnedMeshComponent& component) noexcept {
                component.isMeasuredForLeader_ = true;
                const RenderedView other = component.TakeRenderedView();
                if (other.isDrawn) {
                    view.lod = view.isDrawn ? math::Min(view.lod, other.lod) : other.lod;
                }

                view.isDrawn |= other.isDrawn;
                view.isMeasured |= other.isMeasured;
                view.isSeen |= other.isSeen;
                view.screenSize = math::Max(view.screenSize, other.screenSize);
            });
    }

    return view;
}

void SkinnedMeshComponent::StopTakingRenderedViews() noexcept {
    if (!takesRenderedViews_) {
        return;
    }

    takesRenderedViews_ = false;
    for (const ObjectHandle follower : followers_) {
        (void)GetWorld().With<SkinnedMeshComponent>(follower,
                                                    [](SkinnedMeshComponent& component) noexcept {
                                                        component.isMeasuredForLeader_ = false;
                                                    });
    }
}

void SkinnedMeshComponent::ReleaseLeaderLinks() noexcept {
    if (!HasWorld()) {
        leader_ = ObjectHandle{};
        followers_.Clear();
        return;
    }

    World& world = GetWorld();
    if (!leader_.IsNull()) {
        const ObjectHandle self = Handle();
        (void)world.With<SkinnedMeshComponent>(
            leader_,
            [self](SkinnedMeshComponent& component) noexcept { component.RemoveFollower(self); });
        DetachFromLeader(false);
    }

    // follower는 참조 pose로 돌아간다(정상 경로 — Warning 없음).
    Array<ObjectHandle> followers = Move(followers_);
    followers_.Clear();
    for (const ObjectHandle follower : followers) {
        (void)world.With<SkinnedMeshComponent>(
            follower,
            [](SkinnedMeshComponent& component) noexcept { component.DetachFromLeader(false); });
    }
}

bool SkinnedMeshComponent::TryLeaderBounds(const Transform& world,
                                           ComponentAssetBoundsSource* source,
                                           ComponentBounds& out) const noexcept {
    // UE CalcMeshBound(:2249–2265): 자기 고정 bounds가 먼저(자기 메시), 그다음 leader 고정
    // bounds(leader 메시 bounds × 자기 변환), 그다음 useBoundsFromLeaderPoseComponent·균일
    // scale이면 leader CalcBounds(자기 변환). physics asset 갈래는 물리 단계(CR16)다.
    if (leader_.IsNull() || !HasWorld() || componentUseFixedSkeletonBounds_) {
        return false;
    }

    ComponentBounds own;
    const bool useLeader = useBoundsFromLeaderPoseComponent_ &&
                           IsUniformLeaderBoundsScale(world.scale) && FindMeshBounds(source, own);
    auto bounds =
        GetWorld().With<SkinnedMeshComponent>(leader_, [&](SkinnedMeshComponent& leader) noexcept {
            ComponentBounds fixed;
            // 쓰지 않을 때도 묻는다: 필요한 에셋을 모으는 source가 leader의 메시를 빠뜨리지 않는다.
            const bool isKnown = leader.FindMeshBounds(source, fixed);
            if (leader.componentUseFixedSkeletonBounds_ && isKnown) {
                out = TransformComponentBounds(fixed, world.ToMatrix());
                return true;
            }

            if (useLeader) {
                if (source == nullptr || !leader.TryBoundsFromAssets(world, *source, out)) {
                    out = leader.CalcBounds(world);
                }

                return true;
            }

            return false;
        });
    return bounds && bounds.Value();
}

} // namespace rocks
