#pragma once

#include <Base/Guid.h>
#include <Core/Text/StringView.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetRpc.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
class TypeLease;
} // namespace rocks

namespace rocks::net {

class NetRpcLog;

// 보내기에 이르지 못한 부름을 log에 한 줄로 적는다(net.debug.log_rpc). reference가 null이면 아직
// 번호가 없는 객체다. drop이 None이면 이쪽에서 바로 도는 것이다.
void LogRpcCall(NetRpcLog& log, const TypeLease& type, uint32 rpc, ObjectHandle object,
                const NetObjectReference& reference, NetRpcDrop drop) noexcept;

// 보내지 못한 RPC 호출을 알린다(Docs/Design/GameNetworking 8.11절). 매 frame 부르는 코드가 로그를
// 채우지 않게 (RPC, 까닭)마다 처음 한 번과 그 뒤 10 s에 한 번만 쓰고, 그사이의 수를 적는다. 통계는
// 세지 않는다.
//
// 사용 예:
//   log.Note(registry, access, object, rpc, {.drop = NetRpcDrop::NotOwner}, nowNs);
class NetRpcDropLog {
public:
    // drop.drop은 None이 아니다. nowNs는 줄지 않는다.
    void Note(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
              uint32 rpc, const NetRpcSubmit& drop, uint64 nowNs) noexcept;
    // 객체가 이미 없어졌을 수 있을 때다. name은 "Door::Open"이다.
    void Note(const Guid& function, StringView name, const NetRpcSubmit& drop,
              uint64 nowNs) noexcept;

private:
    // 간격 안에 알린 것이 이만큼이면 나머지는 쓰지 않는다.
    static constexpr usize MaxEntries = 16;

    struct Entry {
        Guid function{};
        uint64 reportedNs = 0;
        // 마지막으로 알린 뒤에 버린 수다.
        uint64 unreported = 0;
        NetRpcDrop reason = NetRpcDrop::None; // None이면 빈 자리다
    };

    Entry entries_[MaxEntries];
    // 자리를 다른 RPC에 내준 것이 알리지 못한 수다.
    uint64 forgotten_ = 0;
};

} // namespace rocks::net
