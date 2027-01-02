#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetRpcStallLimit.h>
#include <NetTransport/NetSendLedger.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/RpcTime.h>

namespace rocks {
class ObjectRegistry;
class StringBuilderBase;
} // namespace rocks

namespace rocks::net {

class NetClientReplication;
class NetMessageSender;
class NetPacketWriter;
class NetPlacedDirectory;
class NetRpcRates;
class NetRpcSendReferences;
class NetStatBlock;
struct NetPacketFate;
struct NetRpcSchema;
struct NetStateNote;
enum class NetRpcWait : uint8;

struct NetClientRpcsDesc {
    NetRpcSettings settings{};
    // 이 월드의 번호다. 하위 4 bit만 본다.
    uint8 worldEpoch = 0;
    // 이 월드의 첫 패킷의 번호다(NetConnection::NextPacketNumber). 앞의 것의 결말은 버린다.
    uint64 firstPacket = 0;
    // 복제하지 않는 레벨의 객체를 이름으로 가리킬 때 쓴다. null이면 그런 인자는 null로 간다.
    NetPlacedDirectory* placed = nullptr;
};

// 클라이언트가 서버로 보내는 RPC다(Docs/Design/GameNetworking 8.14·8.16절). 객체마다 흐름을 두고,
// 신뢰 RPC를 부른 순서로 다시 보내 한 번씩 닿게 한다. 인자는 부른 때에 bit로 만든다.
//
// World마다 하나를 만든다. Registry의 소유 스레드에서만 쓴다. replication과 registry는 이것보다
// 오래 살아야 한다.
//
// 사용 예:
//   NetClientRpcs rpcs(replication, registry, access, {.worldEpoch = epoch, .firstPacket = next});
//   // NetRpcSink::Route
//   if (rpcs.Check(object, rpc) != NetRpcDrop::None) { return RpcRoute::Dropped; }
//   // NetRpcSink::Submit
//   const NetRpcSubmit sent = rpcs.Submit(object, rpc, arguments, nowNs, &stats);
//   // PlayerStart를 받으면
//   rpcs.SetStarted();
//   // 송신 단계마다 한 번, 그 뒤 NetConnectionClient::WriteFrames마다
//   rpcs.BeginPass(nowNs, &stats);
//   rpcs.SendMessages(sender, &stats);
//   return rpcs.WriteFrames(packet, &stats);
//   // 연결의 결말마다
//   rpcs.OnPacketFate(fate, &stats);
//   rpcs.OnMessageDelivered(sequence, &stats);
class NetClientRpcs {
public:
    // 객체 하나의 확정되지 않은 신뢰 RPC의 상한이다. 넘으면 연결을 닫는다. 한꺼번에 가는 것은
    // 그중 앞의 32개다. 회선이 몇 초 멈춰도 계속 부르는 게임이 닫히지 않을 만큼 둔다. 큰 인자
    // (8.17절)는 수에만 든다.
    static constexpr usize MaxStreamCalls = 256;
    static constexpr usize MaxStreamBytes = 64 * 1024;
    // 객체 하나에서 기다리는 비신뢰 RPC의 상한이다. 넘으면 가장 오래된 것을 버린다.
    static constexpr usize MaxUnreliable = 16;

    ROCKS_NETREPLICATION_API NetClientRpcs(const NetClientReplication& replication,
                                           ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           const NetClientRpcsDesc& desc) noexcept;
    ROCKS_NETREPLICATION_API ~NetClientRpcs();
    NetClientRpcs(const NetClientRpcs&) = delete;
    NetClientRpcs& operator=(const NetClientRpcs&) = delete;

    ROCKS_NETREPLICATION_API void SetSettings(const NetRpcSettings& settings) noexcept;

    // 서버가 이 플레이어를 시작시켰다. 그 앞에는 신뢰 RPC를 쥐고만 있는다.
    void SetStarted() noexcept {
        started_ = true;
    }

    // 이제부터 부르는 것의 시각이다(9.26절). 프레임마다, 게임 코드가 돌기 앞에 부른다. 부르지
    // 않았거나 tick이 0이면 모르는 것으로 간다.
    ROCKS_NETREPLICATION_API void SetTime(const RpcTime& time) noexcept;

    // rpc(TypeLease::NetRpcAt)를 지금 보낼 수 있는지다. None이면 된다.
    ROCKS_NETREPLICATION_API NetRpcDrop Check(ObjectHandle object, uint32 rpc) const noexcept;

    // arguments는 NetRpcSink::Submit의 것이다. 결과가 None이면 흐름에 넣었다. 신뢰 RPC를 메모리가
    // 없어 넣지 못했으면(NoMemory) 연결을 닫아야 한다. nowNs는 줄지 않는다.
    ROCKS_NETREPLICATION_API NetRpcSubmit Submit(ObjectHandle object, uint32 rpc,
                                                 Span<const void* const> arguments, uint64 nowNs,
                                                 NetStatBlock* stats) noexcept;

    // 서버에서 한동안 아무것도 오지 않는지다(NetConnection::IsUnstable). 그동안은 막힌 흐름을
    // 경고하지 않는다. BeginPass 앞에 부른다.
    void SetSilent(bool silent) noexcept {
        silent_ = silent;
    }

    // 송신 단계를 시작한다. 이제 보낼 수 없는 것을 버리고 오래 기다린 비신뢰 RPC를 버린다.
    ROCKS_NETREPLICATION_API void BeginPass(uint64 nowNs, NetStatBlock* stats) noexcept;

    // frame에 들어가지 않는 신뢰 RPC를 차례가 되었으면 메시지로 보낸다(8.17절). BeginPass 뒤에 한
    // 번 부른다. 자리가 없으면 다음 단계에 남은 객체부터 한다.
    ROCKS_NETREPLICATION_API void SendMessages(NetMessageSender& sender,
                                               NetStatBlock* stats) noexcept;

    // Rpc frame 하나를 쓴다. 더 쓸 것이 남았으면 참이다.
    ROCKS_NETREPLICATION_API bool WriteFrames(NetPacketWriter& packet,
                                              NetStatBlock* stats) noexcept;

    ROCKS_NETREPLICATION_API void OnPacketFate(const NetPacketFate& fate,
                                               NetStatBlock* stats) noexcept;
    // 상대가 메시지를 처리했다. SendMessages가 보낸 것이 아니면 아무 일도 하지 않는다.
    ROCKS_NETREPLICATION_API void OnMessageDelivered(uint32 sequence, NetStatBlock* stats) noexcept;

    // 남은 것을 모두 버리고 더 받지 않는다. why는 Disconnected나 WorldEnded다.
    ROCKS_NETREPLICATION_API void Close(NetRpcDrop why, NetStatBlock* stats) noexcept;

    // 확정되지 않은 신뢰 RPC가 상한을 넘었다. ReliableOverflow로 닫아야 한다.
    bool HasOverflowed() const noexcept {
        return overflowed_;
    }

    // 확정되지 않은 신뢰 RPC의 인자의 byte 수다.
    usize PendingBytes() const noexcept {
        return pendingBytes_;
    }

    // 흐름에 있는 RPC의 수다. 빈 순번은 세지 않는다.
    ROCKS_NETREPLICATION_API usize PendingCalls() const noexcept;

    // 확정되지 않은 신뢰 RPC의 이름별 수를 한 줄로 쓴다("A::Fire x12, B::Use x3"). 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribePending(StringBuilderBase& out) const noexcept;

    // object의 흐름을 한 줄로 쓴다(net.object): 회차, 다음 순번, 남은 것과 기다리는 까닭. 부른 적이
    // 없으면 쓰지 않는다. nowNs는 BeginPass의 것과 같은 시계다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeStream(NetObjectId object, uint64 nowNs,
                                                         StringBuilderBase& out) const noexcept;
    // 이 RPC(함수의 안정 ID)가 남은 흐름을 한 줄씩 쓴다. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeWaiting(const Guid& rpc,
                                                          StringBuilderBase& out) const noexcept;

private:
    struct Call;
    struct Stream;
    struct Target;

    // 도착을 기다리는 메시지 하나다.
    struct Message {
        uint32 sequence = 0;
        NetPacketItem item{};
    };

    // 여는 중인 frame에 넣은 것 하나다.
    struct Written {
        Stream* stream = nullptr;
        // Stream::reliable의 자리다. 비신뢰는 언제나 맨 앞부터 넣으므로 쓰지 않는다.
        uint32 call = 0;
        bool reliable = false;
        // 항목의 머리부터 인자까지다. 자리는 쓴 버퍼의 첫 bit부터다.
        uint32 start = 0;
        uint32 bits = 0;
    };

    // 캡처의 쪽지다(7.65절). 실은 것이 줄을 떠나기 앞에 부른다.
    NetStateNote NoteOf(const Stream& stream, const Call& call, bool reliable) const noexcept;
    void NoteFrame(NetPacketWriter& packet, usize contentStart) noexcept;
    Result<void> TryPrepare() noexcept;
    Target FindTarget(ObjectHandle object, uint32 rpc) const noexcept;
    // id의 흐름이다. 앞 객체의 것이면 비우고 처음으로 돌린다. 메모리가 없으면 null이다.
    Stream* OpenStream(NetObjectId id, uint8 epoch, NetStatBlock* stats) noexcept;
    NetRpcDrop AddReliable(Stream& stream, Call&& call, StringView name) noexcept;
    NetRpcDrop AddUnreliable(Stream& stream, Call&& call, NetStatBlock* stats) noexcept;
    // 객체 하나나 연결 전체가 상한의 절반을 넘었으면 한 번 경고한다.
    void WarnHalfFull(Stream& stream, StringView name) noexcept;
    void RefreshCalls(Stream& stream, uint64 nowNs, NetStatBlock* stats) noexcept;
    void DropCalls(Stream& stream, NetRpcDrop why, NetStatBlock* stats) noexcept;
    // 통계와 RPC마다의 수를 함께 센다. call은 빈 순번이 아니다.
    // 통계와 RPC마다의 수와 로그에 함께 적는다.
    void CountDrop(NetRpcDrop why, const Stream& stream, const Call& call,
                   NetStatBlock* stats) const noexcept;
    void Count(const NetStat& stat, NetRpcTally what, const NetRpcSchema& rpc,
               NetStatBlock* stats) const noexcept;
    // 인자를 실었다.
    void CountSent(const Call& call, NetStatBlock* stats) const noexcept;
    void RemoveStream(usize position) noexcept;
    NetRpcWait WaitOf(const Stream& stream, usize at) const noexcept;
    // 신뢰 RPC의 맨 앞이 오래 그대로면 알린다.
    void NoteStall(Stream& stream, uint64 nowNs) noexcept;
    // 신뢰 RPC의 크기를 상한에서 뺀다.
    void ReleaseBytes(Stream& stream, const Call& call) noexcept;
    // 빈 순번으로 바꾼다.
    void Empty(Stream& stream, Call& call) noexcept;
    // 거짓이면 자리나 메모리가 없다.
    bool SendHead(Stream& stream, NetMessageSender& sender, NetStatBlock* stats) noexcept;
    // item으로 보낸 것의 결말이다.
    void Settle(const NetPacketItem& item, bool delivered, NetStatBlock* stats) noexcept;
    // 자리가 모자라면 아무것도 남기지 않고 거짓이다.
    bool TryWrite(NetPacketWriter& packet, const Stream& stream, const Call& call, bool reliable,
                  const RpcTime* previous) const noexcept;
    void Commit(NetStatBlock* stats) noexcept;
    void ReportOverflow(NetObjectId object, StringView name) noexcept;

    const NetClientReplication* replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* placed_;
    UniquePtr<NetRpcSendReferences> references_;
    UniquePtr<NetRpcRates> rates_;
    NetRpcSettings settings_;
    Array<UniquePtr<Stream>> streams_;
    HashMap<uint32, uint32> positions_; // 객체의 자리 → streams_의 자리
    Array<Written> written_;
    Array<Message> messages_; // 도착을 기다리는 것이다
    Array<uint8> scratch_;    // 인자나 메시지를 쓰는 자리다
    RpcTime time_{};          // SetTime의 것을 wire의 칸에 맞춘 것이다
    uint64 firstPacket_;
    usize pendingBytes_ = 0;
    uint32 cursor_ = 0;
    uint32 nextMessage_ = 0; // SendMessages가 이 번호의 객체부터 본다
    NetRpcStallLimit stalls_{};
    uint8 worldEpoch_;
    bool silent_ = false;
    bool started_ = false;
    bool closed_ = false;
    bool overflowed_ = false;
    bool warned_ = false; // 상한의 절반을 넘은 것을 알렸다
};

} // namespace rocks::net
