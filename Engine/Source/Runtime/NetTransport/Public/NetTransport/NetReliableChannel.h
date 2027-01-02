#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetStatBlock.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net {

// 신뢰 메시지의 wire 상수다(Docs/Design/GameNetworking 3.6절). 양쪽이 같아야 한다.
//
// 결말이 없는 메시지 수의 상한이다. 받는 쪽도 이만큼 앞선 것까지 붙잡아 둔다.
inline constexpr uint32 NetReliableWindow = 256;
// 나눈 조각의 크기다. 마지막 조각만 짧다. 한 패킷에 ACK와 함께 든다.
inline constexpr usize NetReliableFragmentBytes = 1024;
inline constexpr usize NetMaxReliableMessageBytes = usize{256} << 10;
// 가장 오래된 미확정 메시지부터 센 크기 합의 상한이다. 받는 쪽이 붙잡는 메모리가 이것을 넘지
// 않는다.
inline constexpr usize NetReliableWindowBytes = usize{512} << 10;

// 신뢰 메시지 조각을 적는 장부 항목의 종류다(id = 조각 번호, first = 순번). 연결만 쓴다.
inline constexpr uint32 NetPacketItemMessage = 15;

struct NetReliableDesc {
    // 결말이 없는 채로 보내 두는 메시지 수다. 2의 거듭제곱이고 NetReliableWindow 이하다.
    uint32 window = NetReliableWindow;
    // 보낼 메시지 하나의 최대 크기다(net.reliable.max_message). 받는 쪽의 상한은 이것과 무관하다
    // (SetReceiveLimits). 양쪽의 설정이 달라도 연결이 끊기지 않게 한다. NetMaxReliableMessageBytes
    // 이하다.
    usize maxMessageBytes = NetMaxReliableMessageBytes;
    // 보내지 않은 것과 미확정을 더한 크기의 상한이다(net.reliable.max_queued).
    usize maxQueuedBytes = usize{1} << 20;
};

// 메시지 하나가 대기열에서 차지하는 관리 비용의 어림이다. 작은 메시지가 끝없이 쌓이지 않게 센다.
inline constexpr usize NetReliableMessageCost = 64;

// 큰 내용을 미룰 수 있는 계층이 넣기 전에 묻는 자리다. 다른 계층의 메시지가 밀려 연결이 닫히지 않게
// 대기열의 절반은 남긴 크기다.
struct NetMessageRoom {
    usize now = 0;     // 지금 넣어도 되는 메시지의 크기
    usize largest = 0; // 대기열이 비었을 때의 now. 이보다 큰 메시지는 기다려도 들어가지 않는다
};

// 신뢰 메시지를 보낼 때 고르는 것이다.
struct NetMessageOptions {
    // 내용에 비밀(토큰, 증명)이 있다. 보낸 쪽과 받는 쪽의 패킷 캡처가 내용을 남기지 않는다.
    bool isSecret = false;
    // 캡처에 남길 쪽지다(7.65절). 조각을 실은 패킷마다 note가 붙고, 첫 조각에는 firstNote가 이어
    // 붙는다. 복사해 둔다. 내용을 쓴 계층만 뜻을 안다.
    Span<const uint8> note = {};
    Span<const uint8> firstNote = {};
    // 쪽지를 만들지 못했다. 이것을 실은 패킷의 주석을 버린다.
    bool isNoteCut = false;
};

enum class NetReliableOutcome : uint8 {
    Accepted,
    Invalid,     // 규칙을 어긴 frame이다. 위반이다
    OutOfMemory, // 담지 못했다. ACK하지 않으면 다시 온다
};

// 순서와 도착을 보장하는 메시지 흐름 하나다(Docs/Design/GameNetworking 3.6절). 연결마다 하나이고,
// 큰 메시지는 조각으로 나눠 잃은 조각만 다시 보낸다. NetConnection이 갖고 있으며 위 계층은
// NetConnection::TrySendMessage를 쓴다.
//
// 보내는 쪽: TryQueue로 넣고, 패킷을 만들 때 WriteNext를 되풀이해 싣고, 장부가 정한 결말을
// OnFragmentFate로 넣는다.
// 받는 쪽: Receive에 frame 내용을 넣고, PeekReady가 빌 때까지 차례로 읽고 PopReady로 뺀다.
class ROCKS_NETTRANSPORT_API NetReliableChannel {
public:
    NetReliableChannel() noexcept;
    ~NetReliableChannel() noexcept;

    NetReliableChannel(const NetReliableChannel&) = delete;
    NetReliableChannel& operator=(const NetReliableChannel&) = delete;

    // 오류: InvalidArgument(desc), OutOfMemory.
    Result<void> TryInitialize(const NetReliableDesc& desc) noexcept;

    // 복사해 넣고 순번을 돌려준다. 오류: 비었거나 maxMessageBytes보다 크면 InvalidArgument, 대기
    // 상한을 넘으면 CapacityExceeded, OutOfMemory.
    Result<uint32> TryQueue(Span<const uint8> message,
                            const NetMessageOptions& options = {}) noexcept;

    // 지금까지 넣은 메시지의 쪽지가 쓰는 번호의 뜻이 바뀌었다. 그 메시지를 실은 패킷에는 순번과
    // 크기만 남긴다.
    void RetireNotes() noexcept {
        ++noteSet_;
    }

    // 지금 실을 것이 있는지다(창에 막힌 것은 뺀다).
    bool HasPending() const noexcept {
        return pendingFragments_ != 0;
    }

    // 다음 것 하나를 Message frame으로 쓴다. 다시 보낼 것이 새것보다 먼저다. 실을 것이 없거나 남은
    // 자리에 들어가지 않으면 거짓이다.
    bool WriteNext(NetPacketWriter& packet, NetStatBlock& stats) noexcept;

    // 조각의 결말이다. 이것으로 상대가 처리한 것이 된 메시지의 수다. 순번은 부르기 전의
    // OldestUnconfirmed()부터다. 앞의 메시지가 도착하지 않았으면 뒤의 것은 도착했어도 세지 않는다.
    // 받는 쪽이 순서를 기다리며 붙잡고 있기 때문이다.
    uint32 OnFragmentFate(const NetPacketItem& item, bool delivered) noexcept;

    uint32 OldestUnconfirmed() const noexcept {
        return oldest_;
    }

    // 받은 Message frame의 내용이다. 이미 받은 것은 Accepted이고 아무 일도 없다.
    NetReliableOutcome Receive(NetBitReader& reader) noexcept;

    // 다음 순번의 메시지가 다 왔으면 그 내용이다. 없으면 비어 있다(빈 메시지는 없다). PopReady까지
    // 유효하다.
    Span<const uint8> PeekReady() const noexcept;

    // PeekReady가 준 메시지를 보낸 쪽이 비밀로 표시했는지다. 준 것이 없으면 거짓이다.
    bool IsReadySecret() const noexcept;

    // PeekReady가 준 메시지를 뺀다. 빼지 않으면 다음에 같은 것을 다시 준다.
    void PopReady() noexcept;

    // 받을 메시지의 최대 크기와 순서를 기다리며 붙잡아 둘 수를 바꾼다(인증 전에는 작게). 상수의
    // 상한으로 자른다.
    void SetReceiveLimits(usize maxMessageBytes, uint32 maxHeldMessages) noexcept;

    usize QueuedBytes() const noexcept {
        return queuedBytes_;
    }

    NetMessageRoom Room() const noexcept;

    // 아직 한 번도 싣지 못했거나 다시 실어야 하는 크기의 어림이다.
    usize PendingBytes() const noexcept {
        return waitingBytes_ + usize{pendingFragments_} * NetReliableFragmentBytes;
    }

    // 창에 막혀 기다리는 메시지가 있는지다.
    bool IsWindowFull() const noexcept {
        return waitingBegin_ != waiting_.Size();
    }

    // 순서를 기다리며 붙잡은 메시지 수다.
    uint32 HeldCount() const noexcept {
        return heldCount_;
    }

private:
    struct Outgoing;
    struct Incoming;

    void AdmitWaiting() noexcept;
    void DropDelivered() noexcept;

    NetReliableDesc desc_;
    // 결말이 없는 메시지다. 자리는 순번 % 크기다.
    Array<UniquePtr<Outgoing>> sending_;
    // 창에 들어가지 못한 것이다. waitingBegin_ 앞은 이미 옮긴 빈 칸이다.
    Array<UniquePtr<Outgoing>> waiting_;
    usize waitingBegin_ = 0;
    uint32 nextQueued_ = 0;   // 다음에 넣을 메시지의 순번
    uint32 nextSending_ = 0;  // 다음에 창으로 옮길 순번
    uint32 oldest_ = 0;       // 결말이 없을 수 있는 가장 작은 순번
    uint32 firstPending_ = 0; // 이보다 앞에는 실을 것이 없다
    uint32 pendingFragments_ = 0;
    usize queuedBytes_ = 0;
    usize waitingBytes_ = 0;
    usize sendingBytes_ = 0;
    uint32 noteSet_ = 0; // RetireNotes마다 는다

    Array<UniquePtr<Incoming>> receiving_;
    uint32 nextDelivery_ = 0;
    uint32 heldCount_ = 0;
    usize receivingBytes_ = 0;
    usize maxReceiveBytes_ = NetMaxReliableMessageBytes;
    uint32 receiveWindow_ = NetReliableWindow;
};

} // namespace rocks::net
