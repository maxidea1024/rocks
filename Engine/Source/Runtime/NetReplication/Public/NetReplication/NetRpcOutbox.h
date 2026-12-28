#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetReplication/NetRpc.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
struct FunctionNetMeta;
} // namespace rocks

namespace rocks::net {

class NetBitWriter;
class NetPacketWriter;
class NetPlacedDirectory;
class NetRpcSharedReferences;
class NetServerReplication;
class NetStatBlock;
struct NetPacketItem;

// 연결에 약속한 신뢰 RPC를 더 지킬 수 없게 된 까닭이다. 그 연결은 닫아야 한다.
enum class NetRpcOutboxFailure : uint8 {
    None,
    Overflow, // 확정되지 않은 것이 상한을 넘었다. ReliableOverflow로 닫는다
    Memory,   // 넣을 메모리가 없었다. InternalError로 닫는다
};

// 서버가 클라이언트로 보내는 RPC다(Docs/Design/GameNetworking 8.15절). 인자는 부른 때에 한 번만
// 직렬화하고, 받을 연결마다의 흐름에 넣어 그 객체의 레코드에 실어 보낸다. 신뢰 RPC는 객체마다 부른
// 순서로 한 번씩 돌고, 비신뢰 RPC는 잃을 수 있다.
//
// NetServerReplication이 갖고(Rpcs()) 싣는 것과 결말도 그쪽이 다룬다. 같은 스레드에서만 쓴다.
//
// 사용 예:
//   NetRpcOutbox& rpcs = replication.Rpcs();
//   rpcs.Configure(settings, &stats);
//   const NetRpcSubmit sent = rpcs.Submit(door, rpc, arguments, nowNs);
//   if (sent.drop != NetRpcDrop::None) { ... }
//   ...
//   // 송신 때마다, 복제의 BeginPass 뒤와 WriteState 앞
//   rpcs.BeginPass(nowNs);
//   if (rpcs.FailureOf(connection) != NetRpcOutboxFailure::None) { /* 연결을 닫는다 */ }
class NetRpcOutbox {
public:
    // 연결 하나의 객체 하나에서 확정되지 않은 신뢰 RPC의 상한이다. 연결 전체는
    // NetRpcSettings::maxPendingBytes다.
    static constexpr usize MaxStreamCalls = 256;
    static constexpr usize MaxStreamBytes = 64 * 1024;
    // 연결 하나의 객체 하나에서 기다리는 비신뢰 RPC의 상한이다. 넘으면 오래된 것부터 버린다.
    static constexpr usize MaxUnreliable = 16;

    // NetServerReplication이 만든다. replication·registry·placed는 이것보다 오래 살아야 한다.
    NetRpcOutbox(NetServerReplication& replication, ObjectRegistry& registry,
                 const ObjectAccessContext& access, NetPlacedDirectory* placed) noexcept;
    ~NetRpcOutbox();
    NetRpcOutbox(const NetRpcOutbox&) = delete;
    NetRpcOutbox& operator=(const NetRpcOutbox&) = delete;

    // 언제든 다시 부른다. stats는 null이거나 복제보다 오래 살아야 한다.
    ROCKS_NETREPLICATION_API void Configure(const NetRpcSettings& settings,
                                            NetStatBlock* stats) noexcept;

    // 지금 부르면 받을 연결이 있는지다. rpc는 RPC 번호(TypeLease::NetRpcAt)다. None이 아니면
    // NotRegistered, WrongSide, NoOwner, NoRecipient 가운데 하나다.
    ROCKS_NETREPLICATION_API NetRpcDrop Check(ObjectHandle object, uint32 rpc) const noexcept;

    // 받을 연결 모두에 보낸다. arguments는 매개변수마다 값의 주소다(NetRpcSink::Submit). drop이
    // None이 아니면 아무 연결에도 가지 않는다: Check의 것, BadArgument, TooLarge, NoMemory. 신뢰
    // RPC가 NoMemory면 받을 연결 모두의 FailureOf가 Memory가 된다. 어느 연결 하나에만 넣지 못한
    // 것은 그 연결의 FailureOf로 알린다.
    ROCKS_NETREPLICATION_API NetRpcSubmit Submit(ObjectHandle object, uint32 rpc,
                                                 Span<const void* const> arguments,
                                                 uint64 nowNs) noexcept;

    // 메모리가 없어 인자를 만들지 못한 호출이다. 신뢰 RPC면 받을 연결의 FailureOf가 Memory가 된다.
    ROCKS_NETREPLICATION_API void FailCall(ObjectHandle object, uint32 rpc) noexcept;

    // 낡은 비신뢰 RPC와, 없어진 부분에서 부른 것을 버린다. nowNs는 줄지 않는다.
    ROCKS_NETREPLICATION_API void BeginPass(uint64 nowNs) noexcept;

    // World가 끝난다. 남은 것을 모두 버리고 world_ended로 센다. 객체의 등록을 풀기 앞에 부른다.
    // 뒤에 부르면 객체와 함께 없어진 것으로 센다. 이 뒤에는 Submit하지 않는다.
    ROCKS_NETREPLICATION_API void End() noexcept;

    // None이 아니면 그 연결에는 더 보내지 않는다. 없는 연결이면 None이다.
    ROCKS_NETREPLICATION_API NetRpcOutboxFailure FailureOf(uint32 connection) const noexcept;

    // 이 연결에서 확정되지 않았거나 아직 보내지 않은 것의 수다.
    ROCKS_NETREPLICATION_API usize PendingCalls(uint32 connection) const noexcept;

    // 이 연결에서 확정되지 않은 신뢰 RPC를 이름마다 센 글이다: "Door::Open x3, Pawn::Hit x1". 오류:
    // out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribePending(uint32 connection,
                                                          StringBuilderBase& out) const noexcept;

private:
    friend class NetServerReplication;

    struct Call;
    struct Entry;
    struct Stream;
    struct Peer;
    struct Target;
    enum class Receiver : uint8;

    // frame을 닫기 전에는 보낸 것으로 치지 않는다.
    struct Written {
        Stream* stream = nullptr;
        uint32 entry = 0;
        bool reliable = false;
    };

    // 레코드 하나에 실은 결과다.
    struct Batch {
        usize count = 0;
        bool left = false; // 자리가 모자라 남은 것이 있다
    };

    // 아래는 복제가 부른다.

    Result<void> TryInitialize() noexcept;
    Result<void> TryAddPeer(uint32 connection) noexcept;
    void RemovePeer(uint32 connection) noexcept;
    // 상대가 이 흐름을 더 받지 않는다. 다음에 부르면 순번 0부터다.
    void Drop(uint32 connection, uint32 index, NetRpcDrop why) noexcept;
    // 흐름은 이어지지만 기다리는 것은 보내지 않는다. 신뢰 RPC는 빈 순번이 된다.
    void Suspend(uint32 connection, uint32 index, NetRpcDrop why) noexcept;
    // 흐름에 남은 것이 있는지다. 가는 중인 것과 빈 순번도 센다.
    bool HasCalls(uint32 connection, uint32 index) const noexcept;
    // 실을 수 있는 만큼 싣는다. 신뢰 RPC는 maxItems개까지다. 뒤에 tailBits가 더 들어가게 남긴다.
    Batch Write(uint32 connection, uint32 index, NetBitWriter& writer, usize maxItems,
                uint32 tailBits) noexcept;

    usize WrittenCount() const noexcept {
        return written_.Size();
    }

    // first번째부터 실은 것을 packet의 장부에 적는다.
    void Track(uint32 connection, NetPacketWriter& packet, usize first) const noexcept;
    void DropWritten(usize first) noexcept;
    // 실은 것이 패킷에 남았다.
    void CommitWritten(uint32 connection) noexcept;
    void OnItem(uint32 connection, const NetPacketItem& item, bool delivered) noexcept;

    Peer* FindPeer(uint32 connection) const noexcept;
    Stream* FindStream(uint32 connection, uint32 index) const noexcept;
    Target FindTarget(ObjectHandle object, uint32 rpc) const noexcept;
    Receiver ReceiverOf(uint32 connection, uint32 index, const FunctionNetMeta& net) const noexcept;
    NetRpcSubmit Encode(const Target& target, uint32 rpc, Span<const void* const> arguments,
                        uint64 nowNs, SharedPtr<const Call>& out) noexcept;
    void FailReceivers(const Target& target, const FunctionNetMeta& net) noexcept;
    void FailMemory(Peer& peer, StringView name) noexcept;
    void Add(Peer& peer, uint32 index, const SharedPtr<const Call>& call) noexcept;
    Stream* OpenStream(Peer& peer, uint32 index) noexcept;
    NetRpcDrop AddReliable(Peer& peer, Stream& stream, const SharedPtr<const Call>& call) noexcept;
    void WarnHalfFull(Peer& peer, Stream& stream, StringView name) noexcept;
    // 기다리는 것 가운데 why가 까닭을 내는 것을 버린다. 바뀐 것이 있으면 참이다.
    template <class Why>
    bool DropWaiting(Peer& peer, Stream& stream, Why&& why) noexcept;
    // 비우고 센다.
    void Empty(Peer& peer, Stream& stream, NetRpcDrop why) noexcept;
    void ReleaseBytes(Peer& peer, Stream& stream, const Entry& entry) noexcept;
    // 레코드에 "실을 것이 있음"을 적는다.
    void MarkReady(const Peer& peer, const Stream& stream) noexcept;
    void CountDrop(NetRpcDrop why, uint64 count = 1) const noexcept;

    NetServerReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* placed_;
    NetStatBlock* stats_ = nullptr;
    NetRpcSettings settings_{};
    UniquePtr<NetRpcSharedReferences> references_;
    Array<UniquePtr<Peer>> peers_; // 연결 번호 - 1의 자리
    Array<Written> written_;
};

} // namespace rocks::net
