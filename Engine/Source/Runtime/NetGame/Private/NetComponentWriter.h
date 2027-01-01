#pragma once

#include "NetPlacementSource.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <NetGame/NetComponentState.h>
#include <NetReplication/NetListTrim.h>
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
//   components.Update(true); // 패스마다, 상태를 담기 앞
//   components.Remove(component);
//   // Actor의 등록을 풀 때
//   NetComponentStates states;
//   components.Collect(object, states);
//   replication.Unregister(object);
//   components.Drop(actor, states);
class ROCKS_NETGAME_API NetComponentWriter {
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
    // 같은 때에 부른다. 받는 연결이 바뀌었는데 그것에 붙은 것을 아직 다시 정하게 하지 않았으면
    // areAudiencesFollowed가 거짓이다. 그때는 모두 붙은 곳부터 다시 찾는다.
    void Update(bool areAudiencesFollowed) noexcept;

    // 복제를 끝내기 직전이다. 마지막 값을 쓴다. 실패한 것은 마지막으로 쓴 값이 간다.
    void WriteLast(ObjectHandle actor, NetObjectId object,
                   const NetComponentStates& states) noexcept;

    // 시험이 센다.
    usize Count() const noexcept {
        return states_.Count();
    }

    // NetPlacementWriter::SetReadsAtOnce와 같다.
    void SetReadsAtOnce(bool atOnce) noexcept {
        readsAtOnce_ = atOnce;
    }

    // 붙은 곳을 다시 찾지 않고 자리만 쓴 횟수다.
    uint64 WrittenAtOnce() const noexcept {
        return writtenAtOnce_;
    }

private:
    class Places;

    struct Target {
        ObjectHandle actor{};
        NetObjectId object{};
        ObjectHandle component{};
        ObjectHandle state{};
    };

    // 빌려 둔 것과 앞에 쓴 것이 아직 맞는지를 가리는 횟수들이다. 하나라도 늘면 맞지 않을 수 있다.
    // 상태 객체를 뺀 것은 여기에 없다. 추적도 함께 끝나므로 WriteAtOnce가 그것으로 안다. 다시
    // 더하면 이동으로 적힌다.
    struct Marks {
        uint64 moves = 0;     // World에 적힌 이동과 파괴 요청
        uint64 audiences = 0; // 받는 연결이 바뀐 것

        bool operator==(const Marks&) const noexcept = default;
    };

    Marks Now() const noexcept;
    // 함께 빌릴 수 있는 만큼이다. isAtOnce면 자리만 바뀐 것은 WriteAtOnce로 쓴다. 쓰는 동안 게임이
    // 무엇이든 바꾸면 거기서부터는 하나씩 다시 읽고 거짓을 돌려준다. 남은 묶음도 그래야 한다.
    bool UpdateBatch(Span<const MovedComponent> moved, bool isAtOnce) noexcept;
    // 앞에 쓴 곳에 그대로 붙어 있는 component의 자리만 고쳐 쓴다. 그런 것이 아니면 아무것도 하지
    // 않고 거짓이다. 그때는 Write가 한다.
    bool WriteAtOnce(const MovedComponent& moved, NetObjectId object, const SceneComponent* scene,
                     NetComponentState* state) noexcept;
    // settled가 거짓이면 아직 더하는 중이다. 가리킬 수 없는 것을 알리지 않는다. last면 끝내기 바로
    // 앞이라 다시 할 때가 없다. 할 수 있는 것은 모두 쓴다.
    Result<void> Write(const Target& target, bool teleported, bool settled,
                       bool last = false) noexcept;
    // next의 모드와 자리를 채우고 component가 바뀐 것을 어디까지 적을지 정한다. own은 component의
    // 지금 값이다.
    Result<void> ReadPlace(const Target& target, const NetComponentValues& own, bool settled,
                           NetPlacement& next) noexcept;
    // 자리를 복제하지 않도록 저장된 component인지다.
    bool IsKeptInPlace(const Target& target) const noexcept;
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
    bool readsAtOnce_ = true;
    uint64 writtenAtOnce_ = 0;
    // component와 그 상태 객체다.
    HashMap<ObjectHandle, ObjectHandle> states_;
    Array<MovedComponent> moved_;
    NetListTrim movedTrim_;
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
