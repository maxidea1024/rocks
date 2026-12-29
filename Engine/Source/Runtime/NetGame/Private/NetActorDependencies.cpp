#include "NetActorDependencies.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetInterest.h>
#include <NetReplication/NetServerReplication.h>
#include <World/World.h>

namespace rocks::net {

NetActorDependencies::NetActorDependencies(World& world, NetServerReplication& replication) noexcept
    : world_(world), replication_(replication), targets_(NetAllocator()), sources_(NetAllocator()) {
}

Result<void> NetActorDependencies::TryLink(Links& links, ObjectHandle from,
                                           ObjectHandle to) noexcept {
    auto list = links.FindOrAdd(from, Actors(NetAllocator()));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    Actors& actors = *list.Value().value;
    if (auto kept = actors.TryPushBack(to); !kept) {
        if (actors.IsEmpty()) {
            (void)links.Erase(from);
        }

        return Result<void>::Failure(kept.Error());
    }

    return Result<void>::Success();
}

void NetActorDependencies::Unlink(Links& links, ObjectHandle from, ObjectHandle to) noexcept {
    Actors* actors = links.Find(from);
    ROCKS_ASSERT(actors != nullptr);
    // NoteEnded가 뒤에서부터 지우므로 뒤에서부터 찾는다.
    usize index = actors->Size() - 1;
    while ((*actors)[index] != to) {
        --index;
    }

    (void)actors->TryRemoveAtSwap(index); // 있는 자리다
    if (actors->IsEmpty()) {
        (void)links.Erase(from);
    }
}

bool NetActorDependencies::IsUsable(ObjectHandle actor) const noexcept {
    return world_.HasActor(actor) && !world_.IsPendingDestroy(actor);
}

Result<void> NetActorDependencies::TryAdd(ObjectHandle source, ObjectHandle target) noexcept {
    if (!IsUsable(source) || !IsUsable(target)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (source == target) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Actors* known = targets_.Find(source);
    if (known != nullptr && known->Contains(target)) {
        return Result<void>::Success();
    }

    if (known != nullptr && known->Size() >= NetMaxInterestTargets) {
        ForgetGoneOf(source);
        known = targets_.Find(source);
    }

    if (count_ >= forgetAt_) {
        ForgetGone();
        forgetAt_ = math::Max(usize{64}, count_ * 2);
        known = targets_.Find(source);
    }

    if (known != nullptr && known->Size() >= NetMaxInterestTargets) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto linked = TryLink(targets_, source, target); !linked) {
        return linked;
    }

    if (auto linked = TryLink(sources_, target, source); !linked) {
        Unlink(targets_, source, target);
        return linked;
    }

    ++count_;
    Pass(source, target);
    return Result<void>::Success();
}

void NetActorDependencies::Remove(ObjectHandle source, ObjectHandle target) noexcept {
    const Actors* known = targets_.Find(source);
    if (known == nullptr || !known->Contains(target)) {
        return;
    }

    Unlink(targets_, source, target);
    Unlink(sources_, target, source);
    --count_;
    const NetObjectId from = replication_.Find(source);
    const NetObjectId to = replication_.Find(target);
    if (!from.IsNull() && !to.IsNull()) {
        replication_.Interest().RemoveDependency(from.Index(), to.Index());
    }
}

void NetActorDependencies::NoteRegistered(ObjectHandle actor) noexcept {
    if (const Actors* targets = targets_.Find(actor); targets != nullptr) {
        for (const ObjectHandle target : *targets) {
            Pass(actor, target);
        }
    }

    if (const Actors* sources = sources_.Find(actor); sources != nullptr) {
        for (const ObjectHandle source : *sources) {
            Pass(source, actor);
        }
    }
}

void NetActorDependencies::NoteEnded(ObjectHandle actor) noexcept {
    while (const Actors* targets = targets_.Find(actor)) {
        Remove(actor, (*targets)[targets->Size() - 1]);
    }

    while (const Actors* sources = sources_.Find(actor)) {
        Remove((*sources)[sources->Size() - 1], actor);
    }
}

void NetActorDependencies::ForgetGoneOf(ObjectHandle source) noexcept {
    // 하나도 남지 않으면 목록도 없어지지만, 그것은 첫 자리를 지운 때다.
    const Actors& targets = *targets_.Find(source);
    for (usize index = targets.Size(); index-- > 0;) {
        if (const ObjectHandle target = targets[index]; !IsUsable(target)) {
            Remove(source, target);
        }
    }
}

void NetActorDependencies::ForgetGone() noexcept {
    // 두 표에 같은 것을 지우므로 짝이 맞는다. 아직 등록되어 있는 것은 등록이 풀릴 때 NetInterest가
    // 잊는다.
    for (Links* links : {&targets_, &sources_}) {
        links->ForEach([this](const ObjectHandle&, Actors& others) noexcept {
            for (usize index = others.Size(); index-- > 0;) {
                if (!IsUsable(others[index])) {
                    (void)others.TryRemoveAtSwap(index);
                }
            }
        });
        (void)links->EraseIf([this](const ObjectHandle& actor, const Actors& others) noexcept {
            return others.IsEmpty() || !IsUsable(actor);
        });
    }

    count_ = 0;
    targets_.ForEach(
        [this](const ObjectHandle&, const Actors& targets) noexcept { count_ += targets.Size(); });
}

void NetActorDependencies::Advance() noexcept {
    if (!isBehind_) {
        return;
    }

    isBehind_ = false; // 또 실패하면 다시 선다
    targets_.ForEach([this](const ObjectHandle& source, const Actors& targets) noexcept {
        for (const ObjectHandle target : targets) {
            Pass(source, target);
        }
    });
}

void NetActorDependencies::Pass(ObjectHandle source, ObjectHandle target) noexcept {
    const NetObjectId from = replication_.Find(source);
    const NetObjectId to = replication_.Find(target);
    if (from.IsNull() || to.IsNull()) {
        return;
    }

    // 메모리가 없거나, 파괴를 요청해 여기서 지운 것이 아직 등록되어 있어 자리가 없다. 그동안
    // 대상은 자기 필터로만 간다.
    isBehind_ = !replication_.Interest().TryAddDependency(from.Index(), to.Index()) || isBehind_;
}

} // namespace rocks::net
