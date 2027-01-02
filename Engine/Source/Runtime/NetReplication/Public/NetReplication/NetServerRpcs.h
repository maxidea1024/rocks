#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcLog.h>
#include <NetTransport/NetConnection.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/RpcTime.h>

namespace rocks {
class ObjectRegistry;
} // namespace rocks

namespace rocks::net {

class NetBitReader;
class NetPlacedDirectory;
class NetRpcReceivedReferences;
class NetServerReplication;
class NetStatBlock;
struct NetObjectTextOptions;
struct NetRpcHeader;
struct NetRpcItem;
struct NetRpcPeer;
struct NetRpcSchema;

// RPC를 보낸 접속자다. 본문이 도는 동안의 문맥(RpcContext)이 된다.
struct NetRpcSender {
    // 엔진 Registry의 Player다.
    ObjectHandle player{};
    // 게임이 아는 연결의 번호다.
    uint32 connection = 0;
};

// NetServerRpcs가 게임과 연결에 묻고 알리는 쪽이다. connection은 복제의 연결 번호다.
class NetServerRpcHost {
public:
    // 연결이 닫히는 중이거나 접속자가 떠났으면 거짓이다. 그러면 그 연결이 보낸 것을 돌리지 않는다.
    virtual bool FindSender(uint32 connection, NetRpcSender& sender) noexcept = 0;

    // 이 객체에서 본문을 돌릴 수 있는지다. 파괴를 요청한 Actor와 그 component는 거짓이다.
    virtual bool CanRun(ObjectHandle object) noexcept = 0;

    // 상대가 규칙을 어겼다. rpc는 아직 모르면 비어 있다. 아래 셋에서 연결을 닫아도 된다. 닫으면
    // FindSender가 거짓을 내야 한다. RemoveConnection은 이 안에서 불러도 된다.
    virtual void OnViolation(uint32 connection, StringView rpc, StringView what) noexcept = 0;
    // 한도를 크게 넘겨 계속 보낸다. RpcFlood로 닫는다.
    virtual void OnFlood(uint32 connection, StringView rpc) noexcept = 0;
    // 검증 함수가 거절했다. RpcValidationFailed로 닫는다.
    virtual void OnValidationFailed(uint32 connection, StringView rpc) noexcept = 0;

protected:
    ~NetServerRpcHost() = default;
};

struct NetServerRpcsDesc {
    NetRpcSettings settings{};
    // 레벨의 객체를 이름으로 가리킨 인자를 푼다. null이면 그런 RPC를 버린다.
    NetPlacedDirectory* placed = nullptr;
    // 호스트의 통계다. 있으면 이것보다 오래 살아야 한다.
    NetStatBlock* stats = nullptr;
    // 부른 때가 서버의 지금 tick보다 이만큼까지 앞설 수 있다. 입력 queue의 깊이다. 넘은 것은
    // 자른다.
    uint32 maxLeadTicks = 16;
};

// 서버가 클라이언트에서 받는 RPC다(Docs/Design/GameNetworking 8.16절). 받을 때 소유·종류·빈도를
// 보고 인자를 읽어 대기열에 넣고, 스텝의 앞에서 받은 순서로 돌린다. 상대가 보낸 bit는 모두 믿지
// 않는다.
//
// World마다 하나를 만든다. Registry의 소유 스레드에서만 쓴다. replication·registry·host는 이것보다
// 오래 살아야 한다. 본문 안에서 ReadFrame·ReadMessage·Run·AddConnection을 부르거나 이것을 없애면
// Fatal이다.
//
// 사용 예:
//   NetServerRpcs rpcs(replication, registry, access, host, {.stats = &stats});
//   rpcs.AddConnection(link, nowNs);
//   ...
//   rpcs.SetStarted(link); // PlayerStart를 보낼 때
//   // NetConnectionClient::OnFrame에서 종류가 Rpc면
//   return rpcs.ReadFrame(link, reader, nowNs, tick);
//   // OnMessage에서 종류가 NetRpcMessageKind면
//   return rpcs.ReadMessage(link, message, nowNs, tick);
//   // 스텝의 앞에서
//   rpcs.Run(nowNs);
class NetServerRpcs {
public:
    // 연결 하나의 실행 대기열의 상한이다. 넘으면 받지 않고 다시 보내게 한다.
    static constexpr usize MaxQueuedCalls = 256;
    static constexpr usize MaxQueuedBytes = 128 * 1024;
    // 큰 인자(8.17절)는 하나가 위의 byte를 다 쓸 수 있어 수로 센다. MaxQueuedCalls에는 함께 든다.
    static constexpr usize MaxQueuedLarge = 4;
    // 앞의 것이 아직 오지 않아 붙잡아 두는 것의 상한이다. 둘 다 풀어 놓은 인자의 메모리를 센다.
    static constexpr usize MaxHeldBytes = 128 * 1024;

    ROCKS_NETREPLICATION_API NetServerRpcs(NetServerReplication& replication,
                                           ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           NetServerRpcHost& host,
                                           const NetServerRpcsDesc& desc) noexcept;
    ROCKS_NETREPLICATION_API ~NetServerRpcs();
    NetServerRpcs(const NetServerRpcs&) = delete;
    NetServerRpcs& operator=(const NetServerRpcs&) = delete;

    ROCKS_NETREPLICATION_API void SetSettings(const NetRpcSettings& settings) noexcept;

    // connection은 복제의 연결 번호다. nowNs부터 이 접속자가 부를 수 있다. 오류: 0이거나 이미
    // 있으면 InvalidArgument, OutOfMemory.
    ROCKS_NETREPLICATION_API Result<void> AddConnection(uint32 connection, uint64 nowNs) noexcept;
    // 이 연결의 것을 모두 버린다. 없으면 아무 일도 하지 않는다. why는 Disconnected나 WorldEnded다.
    ROCKS_NETREPLICATION_API void
    RemoveConnection(uint32 connection, NetRpcDrop why = NetRpcDrop::Disconnected) noexcept;
    // 이 접속자가 시작했다. 그 앞에 온 RPC는 위반이다.
    ROCKS_NETREPLICATION_API void SetStarted(uint32 connection) noexcept;

    // Rpc frame의 내용 하나를 읽는다. nowNs는 줄지 않는다. serverTick은 본문의 문맥에 적는
    // 지금 tick이다. 틀린 형식이면 Rejected, 메모리나 자리가 없으면 Retry다.
    ROCKS_NETREPLICATION_API NetFrameOutcome ReadFrame(uint32 connection, NetBitReader& reader,
                                                       uint64 nowNs, uint64 serverTick) noexcept;

    // 종류가 NetRpcMessageKind인 메시지 하나를 읽는다(8.17절). 결과와 인자는 ReadFrame과 같다.
    // 위반은 세고 알릴 뿐 거절하지 않는다. 메시지를 거절하면 연결이 바로 닫힌다.
    ROCKS_NETREPLICATION_API NetFrameOutcome ReadMessage(uint32 connection,
                                                         Span<const uint8> message, uint64 nowNs,
                                                         uint64 serverTick) noexcept;

    // 받은 것을 받은 순서로 돌린다. 게임 코드가 돈다. 빈도를 넘긴 신뢰 RPC는 남는다.
    ROCKS_NETREPLICATION_API void Run(uint64 nowNs) noexcept;

    // 모든 연결의 것을 버린다. World가 끝날 때 부른다.
    ROCKS_NETREPLICATION_API void Clear() noexcept;

    // 돌릴 차례인 것의 수다.
    usize QueuedCount() const noexcept {
        return queue_.Size();
    }

    // 앞의 것을 기다리는 것의 수다.
    usize HeldCount() const noexcept {
        return heldCount_;
    }

    // object에 온 흐름을 연결마다 한 줄로 쓴다(net.object): 회차, 기다리는 순번, 남은 것과 돌지
    // 못한 까닭. 온 적이 없으면 쓰지 않는다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeStream(NetObjectId object,
                                                         const NetObjectTextOptions& options,
                                                         StringBuilderBase& out) const noexcept;
    // 이 RPC(함수의 안정 ID)가 남은 흐름을 한 줄씩 쓴다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeWaiting(const Guid& rpc,
                                                          const NetObjectTextOptions& options,
                                                          StringBuilderBase& out) const noexcept;

private:
    struct Call;
    struct Held;
    struct Stream;
    struct Connection;
    struct Judged;

    Connection* FindConnection(uint32 connection) const noexcept;
    // 빈도 하나를 쓰고, 얼마나 썼는지 RPC마다의 수에 적는다.
    bool TryTakeRate(Connection& from, const NetRpcSchema& schema, uint32 rate, uint32 cost,
                     uint64 nowNs) noexcept;
    Result<void> TryPrepare() noexcept;
    // 머리를 읽은 뒤 항목을 읽을 준비를 한다. null이면 outcome이 답이다. 아니면 EndRead로 끝낸다.
    Connection* BeginRead(uint32 connection, const NetBitReader& reader, const NetRpcHeader& header,
                          NetFrameOutcome& outcome) noexcept;
    void EndRead() noexcept;
    // 위반을 알린다. 연결을 닫을 수 있다.
    void Report(Connection& from, StringView rpc, StringView what) noexcept;
    // 보낸 쪽이 말한 시각에서 있을 수 없는 쪽을 자른다(9.26절).
    RpcTime Trust(RpcTime time, uint64 serverTick) const noexcept;
    NetFrameOutcome ReadItem(Connection& from, const NetRpcItem& item, NetBitReader& reader,
                             uint64 nowNs, uint64 serverTick) noexcept;
    // 소유부터 참조까지 본다(8.16절의 7–11). waits면 앞의 것이 아직이다. reader는 인자의 처음이다.
    Judged Judge(Connection& from, const NetRpcItem& item, const NetRpcPeer& peer,
                 const NetBitReader& reader, bool waits, uint64 nowNs) noexcept;
    void ReadCall(Connection& from, const NetRpcItem& item, const NetRpcSchema& schema,
                  const NetBitReader& reader, Judged& judged) noexcept;
    Stream* OpenStream(Connection& from, NetObjectId id, uint8 epoch) noexcept;
    // 차례인 것과 그것이 풀어 줄 붙잡은 것까지 대기열에 들어가는지다. count와 bytes는 차례인 것의
    // 것이고, 내용이 없으면 0개, 큰 것이면 0 byte다. 대기열이 비었으면 언제나 들어간다.
    bool HasRoomToRelease(const Connection& from, const Stream& stream, usize count,
                          usize bytes) const noexcept;
    // 차례인 큰 인자 하나를 넣을 수 있는지다. 인자를 읽기 전에 안다.
    bool HasRoomForLarge(const Connection& from, const Stream& stream) const noexcept;
    // 이 순번을 받은 것으로 적고, 차례가 된 것을 대기열에 넣는다. 메모리가 없으면 아무것도 바꾸지
    // 않고 거짓이다. call이 null이면 순번만 적는다.
    bool TryAccept(Connection& from, Stream& stream, uint32 ahead, UniquePtr<Call>& call) noexcept;
    // 자리는 잡아 두었다. stream은 신뢰 RPC의 흐름이다. 비신뢰면 null이다.
    void Enqueue(Connection& from, Stream* stream, UniquePtr<Call> call) noexcept;
    // 없는 객체나 RPC면 null이다.
    const NetRpcSchema* SchemaOf(const NetRpcItem& item) const noexcept;
    // 로그에 쓸 이름이다. 모르면 비어 있다.
    StringView NameOf(const NetRpcItem& item) const noexcept;
    void WarnFull(Connection& from, StringView rpc) noexcept;
    void DropHeld(Connection& from, Stream& stream, NetRpcDrop why) noexcept;
    // 끝났으면 참이다. 거짓이면 대기열에 남는다.
    bool Execute(Connection& from, Call& call, uint64 nowNs) noexcept;
    // later면 지금은 할 수 없었고 본문을 부르지 않았다.
    NetRpcDrop Invoke(Connection& from, const Call& call, const NetRpcSender& sender,
                      bool& later) noexcept;
    // 이번 Run에서 돌지 못한 것이 맨 앞에서 오래 막혔으면 알린다.
    void NoteStall(Connection& from, Call& call, uint64 nowNs) noexcept;
    // 없어진 객체와 지난 회차의 흐름을 연결 하나에서 지운다.
    void SweepStreams() noexcept;
    void EraseRemoved() noexcept;
    void EraseConnection(uint32 connection) noexcept;
    // rpc가 null이면 어떤 RPC인지 모르는 것이다. World의 합에만 든다.
    // 통계와 RPC마다의 수와 로그에 함께 적는다. 어떤 RPC인지 모르면 rpc가 null이다.
    void CountDrop(NetRpcDrop why, uint32 connection, const NetRpcItem& item,
                   const NetRpcSchema* rpc) noexcept;
    void CountDrop(NetRpcDrop why, const Call& call) noexcept;
    void CountDrop(NetRpcDrop why, const NetRpcSchema* rpc, const NetRpcLogLine& line) noexcept;
    NetRpcLogLine LineOf(const Call& call) const noexcept;
    void CountReceived(const NetRpcSchema* rpc) noexcept;
    void PublishGauges() noexcept;
    void RequireIdle() const noexcept;

    NetServerReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetServerRpcHost* host_;
    NetPlacedDirectory* placed_;
    NetStatBlock* stats_;
    UniquePtr<NetRpcReceivedReferences> references_;
    NetRpcSettings settings_;
    Array<UniquePtr<Connection>> connections_; // 연결 번호 - 1의 자리
    Array<UniquePtr<Call>> queue_;             // 받은 순서
    usize heldCount_ = 0;
    uint64 runs_ = 0;
    uint32 sweep_ = 0;
    uint32 maxLeadTicks_;
    bool running_ = false;
    bool reading_ = false;
};

} // namespace rocks::net
