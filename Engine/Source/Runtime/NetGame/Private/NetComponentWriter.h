#pragma once

#include "NetPlacementSource.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <NetGame/NetComponentState.h>
#include <NetReplication/NetSchema.h>
#include <NetReplication/NetServerReplication.h>
#include <World/ActorPlacement.h>
#include <World/World.h>

namespace rocks::net {

// Actor 하나의 상태 객체를 모아 둔 것이다.
struct NetComponentStates {
    ObjectHandle items[NetMaxObjectParts];
    usize count = 0;

    Span<const ObjectHandle> View() const noexcept {
        return Span<const ObjectHandle>(items, count);
    }
};

// 서버 World에서 복제하는 component의 자리와 보임을 NetComponentState에 쓴다(Docs/Design/
// GameNetworking 6.35절). World가 바뀌었다고 적은 component만 읽는다. 무엇을 복제할지는
// NetWorldReplication이 정한다. 게임 스레드에서만 쓴다.
//
// 사용 예:
//   auto added = components.TryAdd(actor, object, component, index, context); // 부분을 더한 뒤
//   ...
//   components.Update(); // 패스마다, 상태를 담기 앞
//   components.Remove(component);
//   // Actor의 등록을 풀 때
//   NetComponentStates states;
//   components.Collect(object, states);
//   replication.Unregister(object);
//   components.Drop(actor, states);
class NetComponentWriter {
public:
    // source는 이것보다 오래 산다.
    NetComponentWriter(World& world, NetServerReplication& replication,
                       const NetPlacementSource& source) noexcept;
    NetComponentWriter(const NetComponentWriter&) = delete;
    NetComponentWriter& operator=(const NetComponentWriter&) = delete;

    bool Has(ObjectHandle component) const noexcept {
        return states_.Contains(component);
    }

    // component의 상태 객체다. 없으면 null이다.
    ObjectHandle StateOf(ObjectHandle component) const noexcept;

    // component의 상태 객체를 만들어 object의 부분으로 더하고 지금 값을 쓴다. declared는
    // NetComponentState::SetTarget의 것이다. 다음 Update가 배치를 다시 정한다. 실패하면 아무것도
    // 남지 않는다. 오류: World::NewNetObject와 NetServerReplication::AddSubobject의 오류,
    // component를 읽지 못한 오류, OutOfMemory.
    Result<void> TryAdd(ObjectHandle actor, NetObjectId object, ObjectHandle component,
                        uint32 declared, const NetValueContext& context) noexcept;

    // component의 상태 객체를 뺀다. 없으면 아무것도 하지 않는다. component가 이미 없어도 된다.
    void Remove(ObjectHandle component) noexcept;

    // 다음 Update가 다시 읽는다. 상태 객체가 없으면 무시한다.
    void MarkChanged(ObjectHandle component) noexcept {
        world_.MarkComponentMoved(component);
    }

    // object의 상태 객체를 모은다. 등록을 풀거나 복제를 끝내기 앞에 부른다.
    void Collect(NetObjectId object, NetComponentStates& states) noexcept;
    // 등록을 푼 뒤에 모아 둔 것을 놓는다.
    void Drop(ObjectHandle actor, const NetComponentStates& states) noexcept;

    // 표시된 component의 값을 쓴다. 쓰지 못한 것은 다음에 다시 한다. NetPlacementWriter::Update와
    // 같은 때에 부른다.
    void Update() noexcept;

    // 복제를 끝내기 직전이다. 마지막 값을 쓴다. 실패한 것은 마지막으로 쓴 값이 간다.
    void WriteLast(ObjectHandle actor, NetObjectId object,
                   const NetComponentStates& states) noexcept;

    // 시험이 센다.
    usize Count() const noexcept {
        return states_.Count();
    }

private:
    // component 하나에서 부모 쪽으로 가는 한 걸음이다.
    struct Link {
        ObjectHandle parent{};
        // 부모의 socket 기준이다.
        Transform attached;
        uint8 absolute = 0;
    };

    struct Target {
        ObjectHandle actor{};
        NetObjectId object{};
        ObjectHandle component{};
        ObjectHandle state{};
    };

    // settled가 거짓이면 아직 더하는 중이다. 가리킬 수 없는 것을 알리지 않는다. last면 끝내기 바로
    // 앞이라 다시 할 때가 없다. 할 수 있는 것은 모두 쓴다.
    Result<void> Write(const Target& target, bool teleported, bool settled,
                       bool last = false) noexcept;
    // next의 모드와 자리를 채우고 component가 바뀐 것을 어디까지 적을지 정한다.
    Result<void> ReadPlace(const Target& target, bool follows, bool settled,
                           NetPlacement& next) noexcept;
    Result<Link> ReadLink(ObjectHandle component) const noexcept;
    // link가 붙은 socket의 자리다. space가 Component면 parent 기준이다.
    Transform SocketOf(ObjectHandle link, ObjectHandle parent, TransformSpace space) const noexcept;
    // link가 붙은 socket의 이름을 정한다. 보낼 수 없으면 거짓이고 한 번 알린다. 오류: OutOfMemory.
    Result<bool> FindSocket(const Target& target, ObjectHandle link, Name& name) noexcept;
    void WarnUnnamed(ObjectHandle component, ObjectHandle parent) noexcept;
    // 배치를 처음부터 보내는 레코드에만 싣거나 언제나 싣는다.
    Result<void> SendOnlyFirst(ObjectHandle state, bool first) noexcept;
    void FindFields(ObjectHandle state) noexcept;
    void Forget(ObjectHandle component) noexcept;
    // 알림 없이 없어진 component의 것을 치운다.
    void Purge() noexcept;

    World& world_;
    NetServerReplication& replication_;
    const NetPlacementSource& source_;
    // component와 그 상태 객체다.
    HashMap<ObjectHandle, ObjectHandle> states_;
    Array<MovedComponent> moved_;
    // 이 component가 바뀌지 않아도 다음 Update가 다시 정할 것이다.
    Array<ObjectHandle> recheck_;
    // 이만큼 쌓이면 Purge한다.
    usize purgeAt_ = 64;
    Guid placementField_{};
    // 한 번 알린 타입이다.
    Array<TypeId> toldUnnamed_;
    Array<TypeId> toldInvalid_;
    Array<TypeId> toldSocket_;
};

} // namespace rocks::net
