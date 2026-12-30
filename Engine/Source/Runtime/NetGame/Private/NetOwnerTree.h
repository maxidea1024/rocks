#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetReplication/NetObjectId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetPlacementWriter;
class NetServerReplication;

// 등록한 객체의 소유 연결을 Owner 사슬에서 찾아 NetServerReplication에 적는다(Docs/Design/
// GameNetworking 6.23절). 사슬을 따라 올라가 처음 만나는, 연결을 가진 Actor(PlayerController)의
// 연결이다. World에는 소유물을 찾는 색인이 없으므로 등록한 객체와 그 사슬의 Actor를 트리로 갖는다.
//
// 딸린 객체(NetObjectOrigin::companion)의 소유 연결은 붙은 곳에 따라 다르므로 적지 않고, 사슬이
// 바뀐 것만 placements에 알린다.
//
// 모르는 동안에는 소유 연결이 없는 것으로 둔다. 남의 연결로 가는 일은 없다.
//
// World 알림을 받는 쪽이 아래 함수를 부른다. 게임 스레드에서만 쓴다.
class NetOwnerTree {
public:
    // 사슬이 이보다 길면 소유 연결이 없는 것으로 친다.
    static constexpr uint32 MaxChain = 64;

    // placements는 소유가 바뀐 Actor의 배치를 다시 정하게 한다. null이면 하지 않는다.
    NetOwnerTree(World& world, NetServerReplication& replication,
                 NetPlacementWriter* placements = nullptr) noexcept;
    NetOwnerTree(const NetOwnerTree&) = delete;
    NetOwnerTree& operator=(const NetOwnerTree&) = delete;

    // actor를 object로 등록했다. 소유 연결을 찾아 적는다. 다시 등록했으면 새 번호로 바꾼다. 오류:
    // OutOfMemory(적지 않았다. 다시 부른다).
    Result<void> TryTrack(ObjectHandle actor, NetObjectId object) noexcept;
    // actor의 등록을 풀었다.
    void Untrack(ObjectHandle actor) noexcept;
    // TryTrack이 성공한 등록인지다.
    bool Tracks(ObjectHandle actor, NetObjectId object) const noexcept;
    // actor의 사슬에서 찾은 연결이다. 없거나 모르는 Actor면 0이다.
    uint32 FindConnection(ObjectHandle actor) noexcept {
        return ConnectionOf(Find(actor));
    }

    // actor가 connection(0이 아니다)의 것이다. 오류: OutOfMemory(바뀌지 않았다).
    Result<void> TrySetConnection(ObjectHandle actor, uint32 connection) noexcept;
    // actor가 아직 connection의 것이면 뗀다. 그사이 다른 연결의 것이 됐으면 그대로 둔다.
    void ClearConnection(ObjectHandle actor, uint32 connection) noexcept;

    // actor의 소유자가 바뀌었다.
    void OnOwnerChanged(ObjectHandle actor) noexcept;
    // actor가 없어지고 있다. 그 소유물은 소유자가 없어진다.
    void OnEnding(ObjectHandle actor) noexcept;

    // 소유자가 바뀌어도 알림이 오지 않는 것과 아직 정하지 못한 것을 다시 읽는다. 송신마다 부른다.
    void Recheck() noexcept;

    // 시험이 센다.
    usize Count() const noexcept {
        return count_;
    }

    usize UnsettledCount() const noexcept {
        return unsettled_.Size();
    }

private:
    // 자리 0은 쓰지 않는다.
    struct Node {
        ObjectHandle actor{};
        // 등록하지 않은 Actor면 null이다.
        NetObjectId object{};
        uint32 connection = 0;
        uint32 parent = 0;
        uint32 firstChild = 0;
        uint32 previous = 0;
        // 빈 자리면 다음 빈 자리다.
        uint32 next = 0;
        // unsettled_의 자리 + 1이다. 0이면 들어 있지 않다.
        uint32 unsettled = 0;
    };

    uint32 Find(ObjectHandle actor) const noexcept;
    Result<uint32> TryFindOrAdd(ObjectHandle actor) noexcept;
    // 소유자를 다시 읽어 마디를 옮긴다. 새로 만든 소유자의 마디도 이어서 맞춘다.
    void Settle(uint32 index) noexcept;
    // Settle하고, 옮겼으면 아래의 소유 연결을 다시 적고 쓰지 않게 된 마디를 지운다.
    void Reconsider(uint32 index) noexcept;
    ObjectHandle OwnerOf(ObjectHandle actor) const noexcept;
    bool IsGone(ObjectHandle actor) const noexcept;
    // index가 root이거나 그 아래인지다.
    bool IsWithin(uint32 index, uint32 root) const noexcept;
    void Link(uint32 index, uint32 parent) noexcept;
    void SetUnsettled(uint32 index, bool unsettled) noexcept;
    // 쓰지 않는 마디를 위로 올라가며 지운다.
    void Release(uint32 index) noexcept;
    // 없어진 Actor의 마디를 비우고 자식을 떼어 낸다.
    void Drop(uint32 index) noexcept;
    uint32 ConnectionOf(uint32 index) noexcept;
    // root와 그 아래 객체의 소유 연결을 적는다.
    void Refresh(uint32 root) noexcept;

    World& world_;
    NetServerReplication& replication_;
    NetPlacementWriter* placements_;
    Array<Node> nodes_;
    // ObjectHandle의 slot마다 마디의 번호다. 없으면 0이다. 시작하지 않고 없어진 Actor의 마디가 남아
    // 있는 동안 같은 slot에 새 Actor가 오면 새것을 가리킨다.
    Array<uint32> nodeOf_;
    // 둘 다 nodes_만큼 자리를 잡아 두므로 넣는 데 실패하지 않는다.
    Array<uint32> unsettled_;
    Array<uint32> pass_;
    uint32 firstFree_ = 0;
    uint32 count_ = 0;
    bool warnedDeep_ = false;
};

} // namespace rocks::net
