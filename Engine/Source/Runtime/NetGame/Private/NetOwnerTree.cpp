#include "NetOwnerTree.h"

#include "NetGameLog.h"
#include "NetPlacementWriter.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::net {

namespace {

// nodeOf_를 늘리는 단위다.
constexpr usize NodeOfGrowth = 1024;

} // namespace

NetOwnerTree::NetOwnerTree(World& world, NetServerReplication& replication,
                           NetPlacementWriter* placements) noexcept
    : world_(world), replication_(replication), placements_(placements), nodes_(NetAllocator()),
      nodeOf_(NetAllocator()), unsettled_(NetAllocator()), pass_(NetAllocator()) {
}

uint32 NetOwnerTree::Find(ObjectHandle actor) const noexcept {
    const uint32 index = actor.slot < nodeOf_.Size() ? nodeOf_[actor.slot] : 0;
    return index != 0 && nodes_[index].actor == actor ? index : 0;
}

Result<uint32> NetOwnerTree::TryFindOrAdd(ObjectHandle actor) noexcept {
    using Added = Result<uint32>;
    if (const uint32 known = Find(actor); known != 0) {
        return Added::Success(known);
    }

    if (actor.slot >= nodeOf_.Size()) {
        if (auto grown = nodeOf_.TryResize((actor.slot / NodeOfGrowth + 1) * NodeOfGrowth);
            !grown) {
            return Added::Failure(grown.Error());
        }
    }

    if (firstFree_ == 0) {
        // 처음이면 자리 0도 만든다.
        const usize wanted = nodes_.IsEmpty() ? 2 : nodes_.Size() + 1;
        if (auto reserved = unsettled_.TryEnsureCapacity(wanted); !reserved) {
            return Added::Failure(reserved.Error());
        }

        if (auto reserved = pass_.TryEnsureCapacity(wanted); !reserved) {
            return Added::Failure(reserved.Error());
        }

        while (nodes_.Size() < wanted) {
            if (auto grown = nodes_.TryPushBack(Node{}); !grown) {
                return Added::Failure(grown.Error());
            }
        }

        firstFree_ = static_cast<uint32>(nodes_.Size() - 1);
    }

    // 시작하지 않고 없어진 Actor는 알림이 없어 마디가 Recheck까지 남는다. 여기서 치우면 그 자식의
    // 소유자를 다시 읽다가 이 함수로 돌아온다. 새것이 칸을 갖게만 하고 치우는 것은 Recheck에
    // 맡긴다. 이제 handle로는 찾지 못하므로 들고 있던 것은 비운다.
    if (const uint32 lost = nodeOf_[actor.slot]; lost != 0) {
        // 알림을 받을 Actor면 slot이 돌아오기 앞에 OnEnding이 비웠다.
        ROCKS_ASSERT(nodes_[lost].unsettled != 0);
        if (nodes_[lost].connection != 0) {
            nodes_[lost].connection = 0;
            Refresh(lost);
        }
    }

    const uint32 index = firstFree_;
    nodeOf_[actor.slot] = index;
    ++count_;
    firstFree_ = nodes_[index].next;
    nodes_[index] = Node{};
    nodes_[index].actor = actor;
    return Added::Success(index);
}

bool NetOwnerTree::IsGone(ObjectHandle actor) const noexcept {
    // 시작을 알린 Actor는 정리될 때 Ending이 온다. 그때까지는 소유자다. World는 Ending을 보내기
    // 전에 시작 표시를 내린다.
    auto state = world_.GetActorState(actor);
    return !state ||
           (state.Value() == ActorState::PendingDestroy && !world_.IsActorAnnounced(actor));
}

ObjectHandle NetOwnerTree::OwnerOf(ObjectHandle actor) const noexcept {
    auto owner = world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Owner(); });
    return owner && !owner.Value().IsNull() && !IsGone(owner.Value()) ? owner.Value()
                                                                      : ObjectHandle{};
}

bool NetOwnerTree::IsWithin(uint32 index, uint32 root) const noexcept {
    while (index != 0 && index != root) {
        index = nodes_[index].parent;
    }

    return index != 0;
}

void NetOwnerTree::Link(uint32 index, uint32 parent) noexcept {
    Node& node = nodes_[index];
    if (node.parent == parent) {
        return;
    }

    if (node.parent != 0) {
        if (node.previous != 0) {
            nodes_[node.previous].next = node.next;
        } else {
            nodes_[node.parent].firstChild = node.next;
        }

        if (node.next != 0) {
            nodes_[node.next].previous = node.previous;
        }
    }

    node.parent = parent;
    node.previous = 0;
    node.next = 0;
    if (parent != 0) {
        node.next = nodes_[parent].firstChild;
        if (node.next != 0) {
            nodes_[node.next].previous = index;
        }

        nodes_[parent].firstChild = index;
    }
}

void NetOwnerTree::SetUnsettled(uint32 index, bool unsettled) noexcept {
    Node& node = nodes_[index];
    if (unsettled == (node.unsettled != 0)) {
        return;
    }

    if (unsettled) {
        // 자리를 잡아 두었다.
        (void)unsettled_.TryPushBack(index);
        node.unsettled = static_cast<uint32>(unsettled_.Size());
        return;
    }

    const uint32 last = unsettled_.Last();
    unsettled_[node.unsettled - 1] = last;
    nodes_[last].unsettled = node.unsettled;
    node.unsettled = 0;
    (void)unsettled_.TryPopBack();
}

void NetOwnerTree::Settle(uint32 index) noexcept {
    while (index != 0) {
        const ObjectHandle actor = nodes_[index].actor;
        const ObjectHandle owner = OwnerOf(actor);
        // 시작하지 않은 Actor는 소유자가 바뀌어도 알리지 않는다.
        bool unsettled = !world_.IsActorAnnounced(actor);
        uint32 parent = owner.IsNull() ? 0 : Find(owner);
        uint32 added = 0;
        if (!owner.IsNull() && parent == 0) {
            auto made = TryFindOrAdd(owner);
            unsettled = unsettled || !made;
            added = made ? made.Value() : 0;
            parent = added;
        }

        if (parent != 0 && IsWithin(parent, index)) {
            // 고리다. 풀리면 다시 잇는다.
            parent = 0;
            unsettled = true;
        }

        Link(index, parent);
        SetUnsettled(index, unsettled);
        index = added;
    }
}

void NetOwnerTree::Reconsider(uint32 index) noexcept {
    const uint32 before = nodes_[index].parent;
    Settle(index);
    if (nodes_[index].parent != before) {
        Refresh(index);
        Release(before);
    }
}

void NetOwnerTree::Release(uint32 index) noexcept {
    while (index != 0) {
        Node& node = nodes_[index];
        if (!node.object.IsNull() || node.firstChild != 0 || node.connection != 0) {
            return;
        }

        const uint32 parent = node.parent;
        Link(index, 0);
        SetUnsettled(index, false);
        if (nodeOf_[node.actor.slot] == index) {
            nodeOf_[node.actor.slot] = 0;
        }

        --count_;
        node = Node{};
        node.next = firstFree_;
        firstFree_ = index;
        index = parent;
    }
}

void NetOwnerTree::Drop(uint32 index) noexcept {
    nodes_[index].object = NetObjectId{};
    nodes_[index].connection = 0;
    while (nodes_[index].firstChild != 0) {
        const uint32 child = nodes_[index].firstChild;
        Settle(child);
        if (nodes_[child].parent == index) {
            platform::Fatal("NetOwnerTree could not detach an actor from an owner that is gone");
        }

        Refresh(child);
    }

    Release(index);
}

uint32 NetOwnerTree::ConnectionOf(uint32 index) noexcept {
    for (uint32 step = 0; index != 0; ++step) {
        if (step > MaxChain) {
            if (!warnedDeep_) {
                warnedDeep_ = true;
                Log::Error(LogNetGame,
                           "The owner chain of a replicated actor is longer than {Limit} actors; "
                           "it has no owning connection",
                           MaxChain);
            }

            return 0;
        }

        if (nodes_[index].connection != 0) {
            return nodes_[index].connection;
        }

        index = nodes_[index].parent;
    }

    return 0;
}

void NetOwnerTree::Refresh(uint32 root) noexcept {
    uint32 index = root;
    while (true) {
        const NetObjectId object = nodes_[index].object;
        if (replication_.IsCompanion(object)) {
            if (placements_ != nullptr) {
                placements_->MarkChanged(nodes_[index].actor);
            }
        } else if (!object.IsNull() && replication_.IsRegistered(object)) {
            const uint32 connection = ConnectionOf(index);
            // 넘어가면 앞 소유자에게 계속 간다.
            if (replication_.OwnerOf(object) != connection) {
                if (!replication_.SetOwner(object, connection)) {
                    platform::Fatal("NetOwnerTree holds a connection that replication has removed");
                }

                // 받는 연결이 달라져 부모에 붙은 채로 보낼 수 있는지가 바뀐다.
                if (placements_ != nullptr) {
                    placements_->MarkChanged(nodes_[index].actor);
                }
            }
        }

        if (nodes_[index].firstChild != 0) {
            index = nodes_[index].firstChild;
            continue;
        }

        while (index != root && nodes_[index].next == 0) {
            index = nodes_[index].parent;
        }

        if (index == root) {
            return;
        }

        index = nodes_[index].next;
    }
}

Result<void> NetOwnerTree::TryTrack(ObjectHandle actor, NetObjectId object) noexcept {
    auto index = TryFindOrAdd(actor);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    nodes_[index.Value()].object = object;
    Reconsider(index.Value());
    // 옮기지 않았어도 새 번호에는 적는다.
    Refresh(index.Value());
    return Result<void>::Success();
}

void NetOwnerTree::Untrack(ObjectHandle actor) noexcept {
    if (const uint32 index = Find(actor); index != 0) {
        nodes_[index].object = NetObjectId{};
        Release(index);
    }
}

bool NetOwnerTree::Tracks(ObjectHandle actor, NetObjectId object) const noexcept {
    const uint32 index = Find(actor);
    return index != 0 && nodes_[index].object == object;
}

Result<void> NetOwnerTree::TrySetConnection(ObjectHandle actor, uint32 connection) noexcept {
    auto index = TryFindOrAdd(actor);
    if (!index) {
        return Result<void>::Failure(index.Error());
    }

    nodes_[index.Value()].connection = connection;
    Reconsider(index.Value());
    Refresh(index.Value());
    return Result<void>::Success();
}

void NetOwnerTree::ClearConnection(ObjectHandle actor, uint32 connection) noexcept {
    if (const uint32 index = Find(actor); index != 0 && nodes_[index].connection == connection) {
        nodes_[index].connection = 0;
        Refresh(index);
        Release(index);
    }
}

void NetOwnerTree::OnOwnerChanged(ObjectHandle actor) noexcept {
    if (const uint32 index = Find(actor); index != 0) {
        Reconsider(index);
    }
}

void NetOwnerTree::OnEnding(ObjectHandle actor) noexcept {
    if (const uint32 index = Find(actor); index != 0) {
        Drop(index);
    }
}

void NetOwnerTree::Recheck() noexcept {
    if (unsettled_.IsEmpty()) {
        return;
    }

    // 도는 동안 목록이 바뀐다.
    pass_.Clear();
    for (const uint32 index : unsettled_) {
        (void)pass_.TryPushBack(index);
    }

    for (const uint32 index : pass_) {
        // 앞의 것이 지웠을 수 있다.
        if (nodes_[index].unsettled == 0) {
            continue;
        }

        if (IsGone(nodes_[index].actor)) {
            Drop(index);
        } else {
            Reconsider(index);
        }
    }
}

} // namespace rocks::net
