#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetWatchedClock.h>
#include <NetReplication/NetDeepConst.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcMeter.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class ObjectRegistry;
struct FunctionNetMeta;
} // namespace rocks

namespace rocks::net {

class NetBitWriter;
class NetMessageSender;
class NetRpcArguments;
class NetRpcHold;
class NetRpcNameCounts;
class NetPacketWriter;
class NetPlacedDirectory;
class NetRpcSharedReferences;
class NetServerReplication;
class NetStatBlock;
enum class NetRpcWait : uint8;
struct NetHeldRpc;
struct NetObjectTextOptions;
struct NetPacketItem;
struct NetRpcItem;
struct NetRpcLiterals;
struct NetRpcSchema;
struct NetStateNote;
class NetStateNoteWriter;

// 아직 등록되지 않은 객체를 만났을 때 묻고, 쥔 호출의 결과를 알리는 곳이다(8.11절의 "쥐기").
class NetRpcOutboxHost {
public:
    // 등록하지 않은 object가 앞으로 등록될 수 있으면 그것이 속할 루트이고, 아니면 null이다. 이미
    // 등록한 객체의 부분이 될 것이면 그 객체의 루트다.
    virtual ObjectHandle PendingRootOf(ObjectHandle object) noexcept = 0;

    // 등록하지 않은 object를 앞으로 번호로 가리킬 수 있는지다. RPC를 받지 않는 딸린 객체도
    // 가리킬 수는 있다.
    virtual bool WillHaveNumber(ObjectHandle object) noexcept {
        return !PendingRootOf(object).IsNull();
    }

    // Submit이 held로 답한 호출이 끝났다. result.drop이 None이면 보냈다. 여기서 RPC를 부르지
    // 않는다.
    virtual void OnHeldCall(ObjectHandle object, const NetRpcSchema& rpc,
                            const NetRpcSubmit& result) noexcept = 0;

protected:
    ~NetRpcOutboxHost() = default;
};

// 연결에 약속한 신뢰 RPC를 더 지킬 수 없게 된 까닭이다. 그 연결은 닫아야 한다.
enum class NetRpcOutboxFailure : uint8 {
    None,
    Overflow, // 확정되지 않은 것이 상한을 넘었다. ReliableOverflow로 닫는다
    Memory,   // 넣을 메모리가 없었다. InternalError로 닫는다
};

// SendMessages가 한 일이다.
struct NetRpcMessagesSent {
    uint32 sent = 0;      // 이번에 흐름의 앞에서 나간 것의 수다
    bool waiting = false; // 자리를 기다리는 것이 남았다
};

// 서버가 클라이언트로 보내는 RPC다(Docs/Design/GameNetworking 8.15절). 인자는 부른 때에 한 번만
// 직렬화하고, 받을 연결마다의 흐름에 넣어 그 객체의 레코드에 실어 보낸다. 신뢰 RPC는 객체마다 부른
// 순서로 한 번씩 돌고, 비신뢰 RPC는 잃을 수 있다.
//
// 곧 등록될 객체에 부른 것과 그런 객체를 인자로 넘긴 것은 쥐고 있다가 BeginPass가 보낸다.
//
// NetServerReplication이 갖고(Rpcs()) 싣는 것과 결말도 그쪽이 다룬다. 같은 스레드에서만 쓴다.
//
// 사용 예:
//   NetRpcOutbox& rpcs = replication.Rpcs();
//   rpcs.Configure(settings, &stats);
//   const NetRpcSubmit sent = rpcs.Submit(door, rpc, arguments, nowNs);
//   if (sent.drop != NetRpcDrop::None) { ... }
//   ...
//   // 송신 때마다, 복제의 BeginPass와 JudgePass 뒤와 WriteState 앞
//   rpcs.BeginPass(nowNs);
//   if (rpcs.FailureOf(connection) != NetRpcOutboxFailure::None) { /* 연결을 닫는다 */ }
class NetRpcOutbox {
public:
    // 연결 하나의 객체 하나에서 확정되지 않은 신뢰 RPC의 상한이다. 큰 인자(8.17절)는 수에만 든다.
    // 연결 전체는 큰 인자까지 NetRpcSettings::maxPendingBytes다.
    static constexpr usize MaxStreamCalls = 256;
    static constexpr usize MaxStreamBytes = 64 * 1024;
    // 연결 하나의 객체 하나에서 기다리는 비신뢰 RPC의 상한이다. 넘으면 오래된 것부터 버린다.
    static constexpr usize MaxUnreliable = 16;
    // 등록을 기다리는 객체 하나에 쥐는 호출의 상한이다. 넘으면 새것을 버린다(too_early). 그
    // 가운데 비신뢰 RPC는 MaxUnreliable개까지다. 등록된 객체의 것이 인자만 기다리면 절반에서 풀어
    // 등록되지 않은 인자를 null로 보낸다.
    static constexpr usize MaxHeldCalls = 32;
    static constexpr usize MaxHeldBytes = 16 * 1024;
    // 큰 인자의 크기는 따로 센다.
    static constexpr usize MaxHeldLargeBytes = 64 * 1024;
    // 인자나, 등록된 객체에 더하는 부분이 등록되기를 이보다 오래 기다리지 않는다. 부분의 것은
    // 버린다(too_early). 그 뒤에 선 같은 객체의 것이 영영 막히지 않게 한다. 뒤에 선 것이 흐름의
    // 상한의 절반이 되어도 그렇다. 거리를 판정받지 못하는 객체도 이만큼만 기다린다. 그런 객체의
    // 것은 이미 받는 연결에만 보내고, 그런 인자는 null일 수 있다.
    static constexpr uint32 MaxArgumentWaitMs = 5'000;

    // NetServerReplication이 만든다. replication·registry·placed는 이것보다 오래 살아야 한다.
    NetRpcOutbox(NetServerReplication& replication, ObjectRegistry& registry,
                 const ObjectAccessContext& access, NetPlacedDirectory* placed) noexcept;
    ~NetRpcOutbox();
    NetRpcOutbox(const NetRpcOutbox&) = delete;
    NetRpcOutbox& operator=(const NetRpcOutbox&) = delete;

    // 언제든 다시 부른다. stats는 null이거나 복제보다 오래 살아야 한다.
    ROCKS_NETREPLICATION_API void Configure(const NetRpcSettings& settings,
                                            NetStatBlock* stats) noexcept;

    // host는 SetHost(nullptr)까지 산다. 없으면 등록되지 않은 객체는 모두 NotRegistered이고, 판정을
    // 기다리느라 쥔 것의 결말은 알리지 않는다. 바꾸면 쥔 것을 앞의 host에 WorldEnded로
    // 알리고 버린다.
    ROCKS_NETREPLICATION_API void SetHost(NetRpcOutboxHost* host) noexcept;

    // 지금 부르면 받을 연결이 있거나 쥘 수 있는지다. rpc는 RPC 번호(TypeLease::NetRpcAt)다. None이
    // 아니면 NotRegistered, WrongSide, NoOwner, NoRecipient 가운데 하나다.
    ROCKS_NETREPLICATION_API NetRpcDrop Check(ObjectHandle object, uint32 rpc) const noexcept;

    // 받을 연결 모두에 보낸다. arguments는 매개변수마다 값의 주소다(NetRpcSink::Submit). drop이
    // None이 아니면 아무 연결에도 가지 않는다: Check의 것, BadArgument, TooLarge, TooEarly,
    // NoMemory. 신뢰 RPC가 NoMemory면 받을 연결 모두의 FailureOf가 Memory가 된다. 어느 연결
    // 하나에만 넣지 못한 것은 그 연결의 FailureOf로 알린다. 등록을 기다리는 객체의 것은 아직 약속한
    // 연결이 없으므로 버리기만 한다.
    ROCKS_NETREPLICATION_API NetRpcSubmit Submit(ObjectHandle object, uint32 rpc,
                                                 Span<const void* const> arguments,
                                                 uint64 nowNs) noexcept;

    // 메모리가 없어 인자를 만들지 못한 호출이다. 신뢰 RPC면 받을 연결의 FailureOf가 Memory가 된다.
    ROCKS_NETREPLICATION_API void FailCall(ObjectHandle object, uint32 rpc) noexcept;

    // 쥔 호출 가운데 이제 갈 수 있는 것을 보내고, 낡은 비신뢰 RPC와 없어진 부분에서 부른 것을
    // 버린다. 복제의 JudgePass 바로 뒤에 부른다. nowNs는 줄지 않는다.
    ROCKS_NETREPLICATION_API void BeginPass(uint64 nowNs) noexcept;

    // 패킷에 들어가지 않는 신뢰 RPC를 차례가 되었으면 메시지로 보낸다(8.17절). BeginPass 뒤, 송신
    // 단계마다 연결마다 한 번 부른다. 자리가 없으면 다음 단계에 남은 객체부터 한다. 도착은
    // NetServerReplication::OnMessageDelivered로 듣는다. 큰 상태와 자리를 나눠 쓰려면
    // NetServerReplication::SendLarge로 부른다.
    ROCKS_NETREPLICATION_API NetRpcMessagesSent SendMessages(uint32 connection,
                                                             NetMessageSender& sender) noexcept;

    // object에 쥔 것을 이 까닭으로 끝낸다. 레벨과 함께 없어지는 객체에 쓴다. 이미 흐름에 넣은 것은
    // 그대로다.
    ROCKS_NETREPLICATION_API void DropHeld(ObjectHandle object, NetRpcDrop why) noexcept;

    // World가 끝난다. 남은 것을 모두 버리고 world_ended로 센다. 객체의 등록을 풀기 앞에 부른다.
    // 뒤에 부르면 객체와 함께 없어진 것으로 센다. 이 뒤에는 Submit하지 않는다.
    ROCKS_NETREPLICATION_API void End() noexcept;

    // None이 아니면 그 연결에는 더 보내지 않는다. 없는 연결이면 None이다.
    ROCKS_NETREPLICATION_API NetRpcOutboxFailure FailureOf(uint32 connection) const noexcept;

    // 이 연결에서 확정되지 않았거나 아직 보내지 않은 것의 수다.
    ROCKS_NETREPLICATION_API usize PendingCalls(uint32 connection) const noexcept;

    // 이 연결에서 확정되지 않은 신뢰 RPC의 인자 byte다. NetRpcSettings::maxPendingBytes를 넘으면
    // 연결이 닫힌다.
    ROCKS_NETREPLICATION_API usize PendingBytes(uint32 connection) const noexcept;

    // 등록을 기다리며 쥔 호출의 수다. 받을 연결은 아직 정하지 않았다.
    ROCKS_NETREPLICATION_API usize HeldCalls() const noexcept;

    // 이 연결에서 확정되지 않은 신뢰 RPC를 이름마다 센 글이다: "Door::Open x3, Pawn::Hit x1". 오류:
    // out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribePending(uint32 connection,
                                                          StringBuilderBase& out) const noexcept;

    // 이 연결에서 한동안 아무것도 오지 않는지다(NetConnection::IsUnstable). 그동안은 막힌 흐름을
    // 경고하지 않는다. 부르지 않으면 언제나 오는 것으로 본다. BeginPass 앞에 부른다. 없는 연결이면
    // 아무 일도 하지 않는다.
    ROCKS_NETREPLICATION_API void SetSilent(uint32 connection, bool silent) noexcept;

    // 이 RPC(함수의 안정 ID)가 남은 흐름을 한 줄씩 쓴다: 연결, 객체, 수와 맨 앞의 것이 기다리는
    // 까닭. 오류: out의 것.
    ROCKS_NETREPLICATION_API Result<void> DescribeWaiting(const Guid& rpc,
                                                          const NetObjectTextOptions& options,
                                                          StringBuilderBase& out) const noexcept;

private:
    friend class NetServerReplication;
    friend struct NetStateWriter;

    struct Call;
    struct Entry;
    struct Stream;
    struct Peer;
    struct Target;
    enum class Receiver : uint8;
    enum class Verdict : uint8;
    // 쥔 것을 보낼 때 무엇을 더 기다리지 않는지다.
    enum class Release : uint8 {
        None,
        Arguments, // 인자가 가리키는 객체
        All,       // 등록된 객체에 더하는 부분도
    };

    // frame을 닫기 전에는 보낸 것으로 치지 않는다.
    struct Written {
        Stream* stream = nullptr;
        uint32 entry = 0;
        bool reliable = false;
        // 항목의 머리부터 인자까지다. 자리는 쓴 버퍼의 첫 bit부터다.
        uint32 start = 0;
        uint32 bits = 0;
    };

    // 실은 것을 세는 곳이다. 함께 도는 작업마다 자기 것을 준다.
    struct SentCounts {
        NetRpcSentCounts* rpcs = nullptr;
        NetStatBlock* stats = nullptr;
    };

    // 레코드 하나에 실은 결과다.
    struct Batch {
        usize count = 0;
        usize bits = 0;
        bool left = false;             // 자리가 모자라 남은 것이 있다
        bool isCut = false;            // 그 가운데 maxBits 때문인 것이 있다
        bool headLeft = false;         // 신뢰 RPC를 하나도 싣지 못했다
        bool isUnreliableLeft = false; // 비신뢰 RPC를 하나도 싣지 못했다
    };

    // 아래는 복제가 부른다.

    Result<void> TryInitialize() noexcept;
    Result<void> TryAddPeer(uint32 connection) noexcept;
    void RemovePeer(uint32 connection) noexcept;
    // 상대가 이 흐름을 더 받지 않는다. 다음에 부르면 순번 0부터다.
    void Drop(uint32 connection, uint32 index, NetRpcDrop why) noexcept;
    // RPC가 남지 않은 객체의 흐름을 끝낸다. Drop과 같지만 버릴 것이 없어 이 연결의 것만 고친다.
    // 연결을 쓰는 작업이 부른다. 남은 것이 있으면 Fatal이다.
    void EndIdle(uint32 connection, uint32 index) const noexcept;
    // 흐름은 이어지지만 기다리는 것은 보내지 않는다. 신뢰 RPC는 빈 순번이 된다.
    void Suspend(uint32 connection, uint32 index, NetRpcDrop why) noexcept;
    // object의 등록이나 복제가 곧 끝난다. 쥔 것을 흐름에 넣는다. 등록되지 않은 인자는 null이다.
    void ReleaseHeld(ObjectHandle object) noexcept;
    // 객체가 없어진다. 확정되지 않은 신뢰 RPC 가운데 파괴 레코드에 들어가는 만큼만 남긴다. 등록을
    // 풀기 앞에 부른다. 그 뒤로는 파괴가 나른다(WriteSealed). 다시 보낼 때도 같은 묶음이다.
    void Seal(uint32 index) noexcept;
    bool IsSealed(uint32 connection, uint32 index) const noexcept;
    // 파괴 레코드의 hasRpcs부터 끝까지 쓴다. stream은 이 연결의 회차다.
    void WriteSealed(uint32 connection, uint32 index, uint8 stream,
                     NetBitWriter& writer) const noexcept;
    // 항목 하나를 쓸 때마다 visit(entry, 시작 bit)를 부른다.
    template <class Visit>
    void VisitSealed(uint32 connection, uint32 index, uint8 stream, NetBitWriter& writer,
                     Visit&& visit) const noexcept;
    // 캡처의 쪽지에 적는다(7.65절). 실은 것이 줄을 떠나기 앞에 부른다. 자리는 contentStart부터
    // 센다.
    void NoteWritten(Span<const Written> written, usize contentStart,
                     NetStateNoteWriter& notes) const noexcept;
    // WriteSealed로 쓴 것이다. end는 그것이 끝난 자리다.
    void NoteSealed(uint32 connection, uint32 index, uint8 stream, usize end, usize contentStart,
                    NetStateNoteWriter& notes) const noexcept;
    NetStateNote NoteOf(const Entry& entry, bool reliable) const noexcept;
    // 묶음을 실은 파괴가 패킷에 남았다. 실은 것이 있으면 참이다.
    bool CommitSealed(uint32 connection, uint32 index, const SentCounts& counts) const noexcept;
    // 묶음을 실은 파괴가 도착했다.
    void ConfirmSealed(uint32 connection, uint32 index) noexcept;
    // 흐름에 남은 것이 있는지다. 가는 중인 것과 빈 순번도 센다.
    bool HasCalls(uint32 connection, uint32 index) const noexcept;
    // 지금 실을 수 있는 신뢰 RPC가 있는지다.
    bool HasReliable(uint32 connection, uint32 index) const noexcept;
    // 실을 수 있는 만큼 maxBits까지 싣고 written에 적는다. 신뢰 RPC는 maxItems개까지다. 뒤에
    // tailBits가 더 들어가게 남긴다. written에는 NetMaxPacketItems개의 자리가 있어야 한다.
    Batch Write(uint32 connection, uint32 index, NetBitWriter& writer, usize maxItems,
                uint32 tailBits, usize maxBits, Array<Written>& written) const noexcept;
    // 실은 것을 packet의 장부에 적는다.
    void Track(uint32 connection, NetPacketWriter& packet,
               Span<const Written> written) const noexcept;
    // 메시지에 실은 것을 out에 더한다. 메시지가 처리되면 OnItem으로 돌려준다.
    Result<void> TryListWritten(uint32 connection, Span<const Written> written,
                                Array<NetPacketItem>& out) const noexcept;
    // 필드가 자리를 다 써서 신뢰 RPC를 싣지 못했다. alone이면 레코드가 빈 패킷을 다 썼다. 그런 것이
    // 이어서 두 번이거나, 다른 것과 나눠 쓴 패킷에서 이어서 여덟 번이면 참이다.
    bool NoteCrowded(uint32 connection, uint32 index, bool alone) const noexcept;
    // 실은 것이 패킷에 남았다. written을 비운다.
    void CommitWritten(uint32 connection, Array<Written>& written,
                       const SentCounts& counts) const noexcept;
    void OnItem(uint32 connection, const NetPacketItem& item, bool delivered) noexcept;
    // SendMessages가 보낸 것이면 참이다.
    bool OnMessageDelivered(uint32 connection, uint32 sequence) noexcept;

    // 레코드에 싣는 항목의 머리다.
    static NetRpcItem ItemFor(const Entry& entry, bool reliable) noexcept;
    Peer* FindPeer(uint32 connection) const noexcept;
    Stream* FindStream(uint32 connection, uint32 index) const noexcept;
    Target FindTarget(ObjectHandle object, uint32 rpc) const noexcept;
    // 받을 연결이 하나도 없는 까닭이다. 있으면 None이다. target은 등록한 것이다.
    NetRpcDrop MissingAudience(const Target& target, uint32 rpc) const noexcept;
    // 처음 상태를 담았는지다.
    bool IsCaptured(NetObjectId object) const noexcept;
    // 처음 상태를 담았고 받을 연결이 정해졌는지다.
    bool IsJudged(NetObjectId object) const noexcept;
    Receiver ReceiverOf(uint32 connection, uint32 index, const FunctionNetMeta& net) const noexcept;
    // 부른 때다. 비신뢰 RPC의 수명은 보통 시각으로, 신뢰 RPC가 등록이나 판정을 기다리는 시한은
    // 지켜본 시각으로 잰다: 이쪽이 멈춰 있던 동안에는 등록도 판정도 나아가지 않았다(7.54절).
    struct CallTime {
        uint64 ns = 0;
        NetWatchedTime watched{};
    };
    // values를 받을 연결 모두의 흐름에 넣는다. target은 준비된 것이다.
    NetRpcSubmit Deliver(const Target& target, uint32 rpc, const NetRpcArguments& values,
                         NetRpcLiterals& literals, const CallTime& called) noexcept;
    NetRpcSubmit Encode(const Target& target, uint32 rpc, const NetRpcArguments& values,
                        NetRpcLiterals& literals, const CallTime& called,
                        SharedPtr<const Call>& out) noexcept;

    // --- 쥐기(NetRpcOutboxHold.cpp) ---

    NetRpcSubmit Hold(const Target& target, ObjectHandle object, uint32 rpc,
                      NetRpcArguments&& values, NetRpcLiterals&& literals,
                      const CallTime& called) noexcept;
    // 갈 수 있는 것을 보내고 갈 수 없게 된 것을 버린다. 판정을 더 기다리지 않고 보낸 신뢰 RPC의
    // 수를 돌려준다.
    usize DeliverHeld(ObjectHandle root, uint64 nowNs, Release release) noexcept;
    Verdict Judge(const NetHeldRpc& call, const Target& target, uint64 nowNs,
                  Release release) const noexcept;
    void EndHeld(NetRpcDrop why) noexcept;
    void ReportHeld() noexcept;

    void FailReceivers(const Target& target, const NetRpcSchema& schema) noexcept;
    void SealStream(Peer& peer, Stream& stream) noexcept;
    void FailMemory(Peer& peer, StringView name) noexcept;
    void Add(Peer& peer, uint32 index, const SharedPtr<const Call>& call) noexcept;
    Stream* OpenStream(Peer& peer, uint32 index) noexcept;
    NetRpcDrop AddReliable(Peer& peer, Stream& stream, const SharedPtr<const Call>& call) noexcept;
    // call의 인자가 가리키는 객체가 이 연결에 곧 생기거나 생길지 모른다. 이번 패스의 판정 뒤에
    // 묻는다.
    bool MustWait(uint32 connection, const Call& call) const noexcept;
    // 더 기다리지 않는 것을 앞에서부터 푼다. release면 모두 푼다.
    void Clear(const Peer& peer, Stream& stream, bool release) noexcept;
    // 인자를 기다리는 것이 상한의 절반을 채웠으면 모두 풀고 알린다.
    void ReleaseHalfFull(const Peer& peer, Stream& stream) noexcept;
    // root가 판정받지 못한 채 신뢰 RPC count개를 이미 받는 연결에만 보냈다.
    void WarnUnjudged(ObjectHandle root, usize count) noexcept;
    // 위의 둘이 알리지 않고 센 것을 알린다.
    void WarnQuiet() noexcept;
    void WarnHalfFull(Peer& peer, Stream& stream, StringView name) noexcept;
    // 기다리는 것 가운데 why가 까닭을 내는 것을 버린다. 바뀐 것이 있으면 참이다.
    template <class Why>
    bool DropWaiting(Peer& peer, Stream& stream, Why&& why) noexcept;
    // 비우고 센다.
    void Empty(Peer& peer, Stream& stream, NetRpcDrop why) noexcept;
    void ReleaseBytes(Peer& peer, Stream& stream, const Entry& entry) noexcept;
    // 상대가 본 적이 없는 끝의 빈 순번을 되돌린다.
    void TrimTail(Stream& stream) noexcept;
    NetRpcWait WaitOf(const Peer& peer, const Stream& stream, usize at) const noexcept;
    // 신뢰 RPC의 맨 앞이 오래 그대로면 알린다.
    void NoteStall(Peer& peer, Stream& stream) noexcept;
    // 이 연결로 가는 것을 한 줄로 쓴다. 부른 적이 없으면 쓰지 않는다(net.object).
    void DescribeStream(uint32 connection, uint32 index, StringBuilderBase& out) const noexcept;
    // 흐름의 맨 앞이 큰 인자이고 지금 보낼 수 있는지다.
    bool IsHeadDue(const Peer& peer, const Stream& stream) const noexcept;
    // 거짓이면 자리나 메모리가 없다.
    bool SendHead(Peer& peer, Stream& stream, NetMessageSender& sender) noexcept;
    // 레코드에 "실을 것이 있음"을 적는다.
    void MarkReady(const Peer& peer, const Stream& stream) const noexcept;
    // 통계와 RPC마다의 수와 로그에 함께 적는다. index는 흐름의 객체의 자리다. 순번을 주지 않았거나
    // 비신뢰면 sequence가 null이다.
    void CountDrop(NetRpcDrop why, const Peer& peer, uint32 index, const Call& call,
                   const uint16* sequence) noexcept;
    void CountDrop(NetRpcDrop why, const Peer& peer, const Stream& stream,
                   const Entry& entry) noexcept;
    // 방금 받을 연결마다 넣은 호출을 로그에 적는다.
    void LogCall(const Target& target, const NetRpcSchema& schema, const Call& call,
                 const NetRpcArguments& values, NetRpcLiterals& literals) noexcept;
    // 통계와 RPC마다의 수를 함께 센다. 둘이 어긋나지 않는다.
    void Count(const NetStat& stat, NetRpcTally what, const NetRpcSchema& rpc) noexcept;
    // 인자를 실었다.
    void CountSent(const Entry& entry, const SentCounts& counts) const noexcept;
    // 이번 단계에 부분과 함께 잃은 것을 1초에 한 번까지 알린다.
    void WarnPartCalls(const NetRpcNameCounts& names, uint64 count) noexcept;

    NetDeepConst<NetServerReplication, NetServerReplication*> replication_;
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    NetPlacedDirectory* placed_;
    NetDeepConst<NetStatBlock, NetStatBlock*> stats_;
    NetRpcSettings settings_{};
    NetRpcOutboxHost* host_ = nullptr;
    UniquePtr<NetRpcSharedReferences> references_;
    UniquePtr<NetRpcHold> hold_;
    Array<UniquePtr<Peer>> peers_; // 연결 번호 - 1의 자리
    Array<uint8> scratch_;         // 인자를 쓰는 자리다
    Array<uint8> message_;
    uint64 nowNs_ = 0;      // 마지막으로 받은 시각이다
    NetWatchedClock clock_; // BeginPass마다 간다
    // 묶음에 다 들어가지 않은 것을 다시 알릴 시각과, 그사이 알리지 않은 수다.
    uint64 nextCutWarningNs_ = 0;
    uint64 quietCuts_ = 0;
    // 부분이 먼저 없어져 잃은 신뢰 RPC의 같은 것이다.
    uint64 nextPartWarningNs_ = 0;
    uint64 quietPartCalls_ = 0;
    // 인자를 더 기다리지 않은 흐름의 같은 것이다.
    uint64 nextReleaseWarningNs_ = 0;
    uint64 quietReleases_ = 0;
    // 판정을 더 기다리지 않은 신뢰 RPC의 같은 것이다.
    uint64 nextUnjudgedWarningNs_ = 0;
    uint64 quietUnjudged_ = 0;
};

} // namespace rocks::net
