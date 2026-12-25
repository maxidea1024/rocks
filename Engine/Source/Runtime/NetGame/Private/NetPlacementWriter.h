#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NetGame/NetTransform.h>
#include <NetReplication/NetObjectId.h>
#include <World/ActorPlacement.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetServerReplication;

// 서버 World에서 복제하는 Actor의 자리를 NetTransform에 쓴다(Docs/Design/GameNetworking
// 6.28–6.30절). World가 움직였다고 적은 Actor만 읽는다. NetWorldReplication의 한 부분이다. 게임
// 스레드에서만 쓴다.
//
// 사용 예:
//   auto transform = placements.TryCreate(actor); // 등록하기 앞
//   ... replication.Register ...
//   auto started = placements.TryStart(actor, transform.Value());
//   placements.Update(); // 패스마다, 상태를 담기 앞
//   placements.Drop(actor, transform.Value()); // 등록을 푼 뒤
class NetPlacementWriter {
public:
    NetPlacementWriter(World& world, NetServerReplication& replication) noexcept;
    NetPlacementWriter(const NetPlacementWriter&) = delete;
    NetPlacementWriter& operator=(const NetPlacementWriter&) = delete;

    // actor의 NetTransform을 만들고 지금 월드 자리를 쓴다. 실패하면 아무것도 남지 않는다. 오류:
    // World::NewNetObject의 오류, actor를 읽지 못한 오류.
    Result<ObjectHandle> TryCreate(ObjectHandle actor) noexcept;

    // actor를 등록했다. 다음 Update가 배치를 다시 정한다. 오류: OutOfMemory. 그러면 등록을 풀고
    // Drop을 부른다.
    Result<void> TryStart(ObjectHandle actor, ObjectHandle transform) noexcept;

    // 등록을 풀었거나 등록하지 못했다. 더 읽지 않고 transform을 놓는다. actor에 붙은 것들은 다음
    // Update가 다시 정한다. 둘 다 이미 없어도 된다.
    void Drop(ObjectHandle actor, ObjectHandle transform) noexcept;

    // actor의 배치를 다시 정할 일이 생겼다: 필터·소유 연결·그룹·replicateTransform이 바뀌었다.
    // actor에 직접 붙은 Actor도 다시 정한다. 메모리가 들지 않는다.
    void MarkChanged(ObjectHandle actor) noexcept;
    // component를 부분으로 더하거나 뺐다. 거기에 붙은 Actor를 다시 정한다.
    void MarkAttachedTo(ObjectHandle component) noexcept;

    // 표시된 Actor의 배치를 쓴다. 쓰지 못한 것은 다음에 다시 한다. NetServerReplication::BeginPass
    // 앞에 부른다. 소유 연결이 정해진 뒤여야 한다.
    void Update() noexcept;

    // 복제를 끝내기 직전이다. 마지막 자리를 쓴다. 실패한 것은 마지막으로 쓴 값이 간다.
    void WriteLast(ObjectHandle actor) noexcept;

    // 등록한 actor의 NetTransform이다. 없으면 null이다.
    ObjectHandle TransformOf(NetObjectId object) const noexcept;

private:
    struct Attachment {
        bool found = false;
        NetPlacementTarget target = NetPlacementTarget::Root;
        ObjectHandle parent{};
        uint8 declared = 0;
    };

    // object가 null이면 아직 등록하지 않았다. last면 끝내기 직전이다.
    Result<void> Write(ObjectHandle actor, NetObjectId object, ObjectHandle transform,
                       bool teleported, bool last) noexcept;
    // next의 모드와 자리를 채운다. 끝낼 때 붙어 있으면 world에 월드 자리를 넣고 hasWorld를 세운다.
    // 부모의 이동을 볼지도 여기서 정한다.
    Result<void> ReadRoot(ObjectHandle actor, NetObjectId object, ObjectHandle root, bool follows,
                          bool last, NetPlacement& next, Transform& world, bool& hasWorld) noexcept;
    void FindFields(ObjectHandle transform) noexcept;
    // 배치와 속도를 처음부터 보내는 레코드에만 싣거나 언제나 싣는다.
    Result<void> SendOnlyFirst(ObjectHandle transform, bool first) noexcept;
    void MarkAttachedToActor(ObjectHandle actor) noexcept;
    // component에 붙은 것을 상대 값으로 보낼 수 있는지와 그 대상이다.
    Attachment FindAttachment(ObjectHandle actor, NetObjectId object,
                              ObjectHandle component) noexcept;
    // 보낸 배치를 따라 parent에서 위로 가면 actor가 나오는지다. 서로의 다른 component에 붙은
    // Actor는 World에서는 고리가 아니지만, 받는 쪽은 서로가 먼저 생기기를 기다린다.
    bool WaitsFor(ObjectHandle parent, ObjectHandle actor) noexcept;
    // socket의 이름이다. 보낼 수 없으면 값이 없는 오류다.
    Result<Name> NameOf(StringView socket) const noexcept;
    TypeId TypeOf(ObjectHandle object) const noexcept;

    World& world_;
    NetServerReplication& replication_;
    Array<MovedActor> moved_;
    // 이 Actor가 바뀌지 않아도 다음 Update가 다시 정할 것이다.
    Array<ObjectHandle> recheck_;
    // NetTransform의 placement와 velocity다.
    Guid firstFields_[2]{};
    // 한 번 알린 타입이다.
    Array<TypeId> toldUnreachable_;
    Array<TypeId> toldInvalid_;
    Array<TypeId> toldSocket_;
};

} // namespace rocks::net
