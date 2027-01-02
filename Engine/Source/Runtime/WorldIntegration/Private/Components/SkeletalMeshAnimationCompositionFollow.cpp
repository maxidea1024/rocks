#include "SkeletalMeshAnimationCompositions.h"

#include <AnimationRuntime/Composition/AnimationCompositionBlendPhase.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ComponentMovers.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 재생 하나가 다른 재생을 따르는 관계와 Tick 간선이다(Docs/Design/AnimationComposition 6.12절).
namespace rocks {

namespace skeletal_mesh_animation_compositions {

constexpr LogCategory LogSkeletalMeshAnimationCompositionFollow{
    "WorldIntegration.SkeletalMeshAnimationCompositionFollow"};

} // namespace skeletal_mesh_animation_compositions

template <class Function>
void SkeletalMeshAnimationCompositions::ReadCompositionsOf(const SkeletalMeshComponent& owner,
                                                           ObjectHandle mesh,
                                                           Function&& function) const noexcept {
    if (mesh == owner.Handle()) {
        function(*this);
        return;
    }

    if (!owner.HasWorld()) {
        return;
    }

    // 사라진 컴포넌트면 부르지 않는다.
    (void)owner.GetWorld().With<SkeletalMeshComponent>(
        mesh, [&](const SkeletalMeshComponent& component) noexcept {
            if (component.animationCompositions_) {
                function(*component.animationCompositions_);
            }
        });
}

Result<void> SkeletalMeshAnimationCompositions::CheckFollowable(
    AnimationCompositionHandle handle) const noexcept {
    if (const Waiting* waiting = FindWaiting(handle)) {
        const bool isBlendingOut =
            waiting->settings.resume &&
            waiting->settings.resume->phase != AnimationCompositionBlendPhase::In;
        return isBlendingOut ? Result<void>::Failure(ErrorCode::Unsupported)
                             : Result<void>::Success();
    }

    const auto playing = player_.Find(handle);
    if (!playing) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    return playing->phase == AnimationCompositionBlendPhase::In
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<void> SkeletalMeshAnimationCompositions::Follow(SkeletalMeshComponent& owner,
                                                       AnimationCompositionHandle handle,
                                                       ObjectHandle leaderMesh,
                                                       AnimationCompositionHandle leader) noexcept {
    if (auto valid = CheckFollowable(handle); !valid) {
        return valid;
    }

    Result<void> leaderState = Result<void>::Failure(ErrorCode::StaleHandle);
    ReadCompositionsOf(owner, leaderMesh,
                       [&](const SkeletalMeshAnimationCompositions& compositions) noexcept {
                           leaderState = compositions.CheckFollowable(leader);
                       });
    if (!leaderState) {
        return leaderState;
    }

    if (handle == leader) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const FollowLink link{handle, leaderMesh, leader};
    if (LeadsBack(owner, link)) {
        return Result<void>::Failure(ErrorCode::CycleDetected);
    }

    FollowLink* current = FindFollow(handle);
    if (current == nullptr) {
        if (auto reserved = follows_.TryEnsureCapacity(follows_.Size() + 1); !reserved) {
            return reserved;
        }
    }

    if (Waiting* waiting = FindWaiting(handle)) {
        // 일시정지는 leader가 정한다. 시작할 때 따르기 시작한다.
        waiting->paused = false;
    } else if (auto joined = Join(owner, link); !joined) {
        return joined;
    }

    if (current != nullptr) {
        *current = link;
    } else {
        const auto added = follows_.TryPushBack(link);
        ROCKS_ASSERT(added.IsOk());
    }

    UpdateTimingEdges(owner);
    Drain(owner);
    return Result<void>::Success();
}

Result<void>
SkeletalMeshAnimationCompositions::StopFollowing(SkeletalMeshComponent& owner,
                                                 AnimationCompositionHandle handle) noexcept {
    if (FindWaiting(handle) == nullptr) {
        if (auto stopped = player_.StopFollowing(handle); !stopped) {
            return stopped;
        }
    }

    for (usize index = follows_.Size(); index-- > 0;) {
        if (follows_[index].handle == handle) {
            (void)follows_.TryRemoveAtSwap(index);
        }
    }

    UpdateTimingEdges(owner);
    return Result<void>::Success();
}

bool SkeletalMeshAnimationCompositions::LeadsBack(const SkeletalMeshComponent& owner,
                                                  const FollowLink& link) const noexcept {
    FollowLink at = link;
    // 이미 있는 관계에는 고리가 없으므로 끝난다.
    while (at.leader != link.handle) {
        Optional<FollowLink> next;
        ReadCompositionsOf(owner, at.leaderMesh,
                           [&](const SkeletalMeshAnimationCompositions& compositions) noexcept {
                               if (const FollowLink* found = compositions.FindFollow(at.leader)) {
                                   next = *found;
                               }
                           });
        if (!next) {
            return false;
        }

        at = *next;
    }

    return true;
}

Result<void> SkeletalMeshAnimationCompositions::Join(const SkeletalMeshComponent& owner,
                                                     const FollowLink& link) noexcept {
    bool isPlaying = false;
    Result<void> joined = Result<void>::Success();
    ReadCompositionsOf(owner, link.leaderMesh,
                       [&](const SkeletalMeshAnimationCompositions& compositions) noexcept {
                           if (compositions.player_.Find(link.leader)) {
                               isPlaying = true;
                               joined =
                                   player_.Follow(link.handle, compositions.player_, link.leader);
                           }
                       });
    // 로드를 기다리는 leader다. 그사이에 사라졌으면 다음 진행이 관계를 푼다.
    return isPlaying ? Move(joined) : player_.HoldForLeader(link.handle, link.leader);
}

void SkeletalMeshAnimationCompositions::JoinStarted(SkeletalMeshComponent& owner,
                                                    AnimationCompositionHandle handle) noexcept {
    const FollowLink* link = FindFollow(handle);
    if (link == nullptr) {
        return;
    }

    if (auto joined = Join(owner, *link); !joined) {
        Log::Warning(
            skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositionFollow,
            "An animation composition on skinned mesh {Mesh} plays on its own time because it "
            "could not follow another one after loading: {Error}",
            owner.GetSkinnedAsset().asset, ErrorCodeName(joined.Error()));
        (void)StopFollowing(owner, handle);
        return;
    }

    UpdateTimingEdges(owner);
}

void SkeletalMeshAnimationCompositions::TakeLeaderPaths(SkeletalMeshComponent& owner) noexcept {
    if (follows_.IsEmpty() && timingEdges_.IsEmpty()) {
        return;
    }

    for (usize index = follows_.Size(); index-- > 0;) {
        const FollowLink link = follows_[index];
        if (!TakeLeaderPath(owner, link)) {
            (void)player_.StopFollowing(link.handle);
            (void)follows_.TryRemoveAtSwap(index);
        }
    }

    UpdateTimingEdges(owner);
}

bool SkeletalMeshAnimationCompositions::TakeLeaderPath(const SkeletalMeshComponent& owner,
                                                       const FollowLink& link) noexcept {
    const bool isWaiting = FindWaiting(link.handle) != nullptr;
    if (!isWaiting) {
        // leader가 끝나 저절로 풀렸을 수 있다.
        const auto status = player_.Find(link.handle);
        if (!status || status->leader != link.leader) {
            return false;
        }
    }

    bool hasLeader = false;
    ReadCompositionsOf(
        owner, link.leaderMesh,
        [&](const SkeletalMeshAnimationCompositions& compositions) noexcept {
            hasLeader = compositions.FindWaiting(link.leader) != nullptr ||
                        compositions.player_.Find(link.leader).HasValue();
            // 같은 재생기의 구간은 프레임 안에서 가져간다.
            if (isWaiting || &compositions == this) {
                return;
            }

            const auto taken = player_.TakeLeaderPath(link.handle, compositions.player_);
            // 마지막 프레임에 끝난 leader의 구간도 가져왔다.
            hasLeader = hasLeader || taken || taken.Error() != ErrorCode::NotFound;
            if (!taken && taken.Error() != ErrorCode::NotFound) {
                Log::Warning(
                    skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositionFollow,
                    "An animation composition on skinned mesh {Mesh} jumped to the one it follows "
                    "without events or root motion: {Error}",
                    owner.GetSkinnedAsset().asset, ErrorCodeName(taken.Error()));
            }
        });
    return hasLeader;
}

void SkeletalMeshAnimationCompositions::SkipFollowedTime(SkeletalMeshComponent& owner) noexcept {
    TakeLeaderPaths(owner);
    player_.ForgetLeaderPaths();
}

void SkeletalMeshAnimationCompositions::ReleaseFollows(SkeletalMeshComponent& owner) noexcept {
    // World가 사라지는 중이면 간선도 함께 사라진다.
    if (silent_ || !owner.HasWorld()) {
        follows_.Clear();
        timingEdges_.Clear();
        return;
    }

    TakeLeaderPaths(owner);
}

SkeletalMeshAnimationCompositions::FollowLink*
SkeletalMeshAnimationCompositions::FindFollow(AnimationCompositionHandle handle) noexcept {
    for (FollowLink& link : follows_) {
        if (link.handle == handle) {
            return &link;
        }
    }

    return nullptr;
}

const SkeletalMeshAnimationCompositions::FollowLink*
SkeletalMeshAnimationCompositions::FindFollow(AnimationCompositionHandle handle) const noexcept {
    for (const FollowLink& link : follows_) {
        if (link.handle == handle) {
            return &link;
        }
    }

    return nullptr;
}

// --- Tick 간선 ---

void SkeletalMeshAnimationCompositions::UpdateTimingEdges(SkeletalMeshComponent& owner) noexcept {
    if (!owner.HasWorld()) {
        timingEdges_.Clear();
        return;
    }

    Array<TimingEdge> wanted(allocator_);
    auto collected = CollectTimingEdges(owner, wanted);
    // 걸 자리를 먼저 마련해야 건 간선을 잊지 않는다.
    if (collected) {
        collected = timingEdges_.TryReserve(timingEdges_.Size() + wanted.Size());
    }

    if (!collected) {
        // 다음 진행이 다시 본다. 그동안 한 프레임 늦을 수 있다.
        Log::Warning(
            skeletal_mesh_animation_compositions::LogSkeletalMeshAnimationCompositionFollow,
            "Skinned mesh {Mesh} could not order its tick after the meshes that its animation "
            "compositions follow: {Error}",
            owner.GetSkinnedAsset().asset, ErrorCodeName(collected.Error()));
        return;
    }

    World& world = owner.GetWorld();
    for (usize index = timingEdges_.Size(); index-- > 0;) {
        const TimingEdge edge = timingEdges_[index];
        if (!HasEdge(wanted.View(), edge)) {
            (void)world.RemoveTickPrerequisite({edge.after}, {edge.before}, TickEdgeSource::Timing);
            (void)timingEdges_.TryRemoveAtSwap(index);
        }
    }

    for (const TimingEdge& edge : wanted) {
        // Tick하지 않는 메시에는 걸 것이 없다. 켜면 다음 진행이 건다.
        if (!HasEdge(timingEdges_.View(), edge) &&
            world.AddTickPrerequisite({edge.after}, {edge.before}, TickEdgeSource::Timing)) {
            const auto added = timingEdges_.TryPushBack(edge);
            ROCKS_ASSERT(added.IsOk());
        }
    }
}

Result<void>
SkeletalMeshAnimationCompositions::CollectTimingEdges(const SkeletalMeshComponent& owner,
                                                      Array<TimingEdge>& out) const noexcept {
    Array<ObjectHandle> movers(allocator_);
    if (!follows_.IsEmpty() && owner.IsPlayingRootMotion()) {
        if (auto collected = CollectTimeMovers(owner, movers); !collected) {
            return collected;
        }
    }

    const auto add = [&out](const TimingEdge& edge) noexcept {
        return HasEdge(out.View(), edge) ? Result<void>::Success() : out.TryPushBack(edge);
    };
    for (const FollowLink& link : follows_) {
        if (link.leaderMesh == owner.Handle()) {
            continue;
        }

        if (auto added = add({owner.Handle(), link.leaderMesh}); !added) {
            return added;
        }

        for (const ObjectHandle mover : movers) {
            // leader가 더 늦은 단계에서 Tick하면 이동을 그 단계로 미루지 않는다.
            if (!CanTickBefore(owner.GetWorld(), link.leaderMesh, mover)) {
                continue;
            }

            if (auto added = add({mover, link.leaderMesh}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void>
SkeletalMeshAnimationCompositions::CollectTimeMovers(const SkeletalMeshComponent& owner,
                                                     Array<ObjectHandle>& out) noexcept {
    World& world = owner.GetWorld();
    ObjectHandle root;
    (void)world.With<Actor>(owner.GetOwner(), [&](const Actor& actor) noexcept {
        // 움직임을 스스로 가져가는 Actor만 이동의 Tick에서 시간을 진행한다(8.3.2절).
        root = actor.ConsumesRootMotion() ? actor.RootComponent() : ObjectHandle{};
    });
    if (root.IsNull()) {
        return Result<void>::Success();
    }

    if (auto collected = CollectComponentMovers(world, root, out); !collected) {
        return collected;
    }

    // 이동 컴포넌트가 없으면 메시가 나온다.
    for (usize index = out.Size(); index-- > 0;) {
        if (out[index] == owner.Handle()) {
            (void)out.TryRemoveAtSwap(index);
        }
    }

    return Result<void>::Success();
}

bool SkeletalMeshAnimationCompositions::HasEdge(Span<const TimingEdge> edges,
                                                const TimingEdge& edge) noexcept {
    for (const TimingEdge& other : edges) {
        if (other.after == edge.after && other.before == edge.before) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
