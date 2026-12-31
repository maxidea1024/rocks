#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/BoundedSpscQueue.h>
#include <Core/Result.h>
#include <NetBase/NetStatBlock.h>
#include <NetSocket/NetSocket.h>
#include <NetTransport/NetProtocol.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Task/DedicatedLane.h>

namespace rocks::net {

inline constexpr uint32 NetReceiveLaneMaxSlots = 65'536;

struct NetReceiveLaneDesc {
    // 줄에 담는 datagram 수다. 2의 거듭제곱으로 올린다.
    uint32 slotCount = 4096;
    // 거짓이면 스레드를 만들지 않고 Step이 읽는다.
    bool isThreaded = true;
    // 스레드가 바퀴마다 읽기 앞에 부른다. 다음에 부를 때까지의 ns(1 이상)를 돌려준다. 오류는 읽기의
    // 오류와 같이 다룬다. 스레드가 없으면 부르지 않는다.
    Result<uint64> (*work)(void* context, NetStatBlock& stats) noexcept = nullptr;
    void* workContext = nullptr;
    // 시험이 스레드 생성의 실패를 만든다(DedicatedLaneConfig와 같다).
    DedicatedLaneLauncher launch = nullptr;
    void* launchContext = nullptr;
};

// 소켓 하나를 읽어 줄에 넣는 전용 스레드다(Docs/Design/GameNetworking 7.52절). 연결도 게임 코드도
// 모른다. 자리가 없으면 읽기를 멈추고 나머지를 OS 버퍼에 둔다.
//
// 읽는 loop는 DedicatedLane의 작업 하나다. 멈추라는 요청이나 소켓 오류를 보면 작업이 끝난다.
//
// Stats를 빼면 모든 함수를 만든 스레드에서 부른다. 만든 스레드에서 없앤다(아니면 Fatal).
class ROCKS_NETTRANSPORT_API NetReceiveLane {
public:
    explicit NetReceiveLane(Allocator& allocator) noexcept;
    ~NetReceiveLane() noexcept;

    NetReceiveLane(const NetReceiveLane&) = delete;
    NetReceiveLane& operator=(const NetReceiveLane&) = delete;

    // 자리와 줄을 잡는다. 한 번만 부른다. 오류: OutOfMemory, 자리의 수가 0이거나
    // NetReceiveLaneMaxSlots보다 크면 InvalidArgument.
    Result<void> TryInitialize(const NetReceiveLaneDesc& desc) noexcept;

    // 읽기 시작한다. socket은 Stop까지 그 자리에 있어야 한다. 오류: 스레드나 작업을 만들지 못하면
    // DedicatedLane의 것. 실패하면 시작하지 않은 것과 같다.
    Result<void> TryStart(NetSocket& socket) noexcept;

    // 지금 소켓에 와 있는 것을 자리만큼 줄에 넣고 읽기를 멈춘다. 돌아오면 아무도 소켓을 읽지
    // 않는다. 멈춰 있으면 아무 일도 하지 않는다.
    void Pause() noexcept;

    // 다시 읽는다. 오류가 남아 있으면 ForgetError 뒤의 Resume까지 읽지 않는다. 작업을 넣지 못하면
    // 그 오류를 돌려주고 Error에도 남긴다.
    Result<void> Resume() noexcept;

    // Pause로 멈춘 것이 아닌지다. 오류로 끝난 것도 참이다.
    bool IsRunning() const noexcept {
        return isRunning_;
    }

    // 멈추고 스레드를 끝낸다. 다시 시작하지 않는다.
    void Stop() noexcept;

    // 스레드가 없으면 지금 읽는다. 있으면 아무 일도 하지 않는다.
    void Step() noexcept;

    // 소켓을 더 읽을 수 없게 한 오류다. Drain보다 먼저 읽는다: 이 값을 본 뒤에 줄이 비었으면 오류
    // 앞에 온 것을 모두 꺼낸 것이다.
    ErrorCode Error() const noexcept {
        return error_.Load<platform::MemoryOrder::Acquire>();
    }

    // 이때까지 소켓에 온 것은 모두 줄에 넣었다. Drain보다 먼저 읽는다: 이 값을 본 뒤에 줄이
    // 비었으면 그때까지 온 것을 모두 꺼낸 것이다. 조용할 때는 많아야 50 ms 뒤처진다. 줄이 찼으면
    // 나아가지 않는다. 소켓이 빈 것을 아직 보지 못했으면 0이다.
    uint64 ReadThroughNs() const noexcept {
        return readThroughNs_.Load<platform::MemoryOrder::Acquire>();
    }

    // 소켓을 다시 연 뒤 부른다. 멈춘 동안에만 부른다.
    void ForgetError() noexcept;

    // 온 차례대로 most개까지 handle(const NetReceiveSlot&)에 넘기고 그 수를 돌려준다. 자리는 그
    // 호출이 끝나면 다시 쓰인다.
    template <class Handle>
    uint32 Drain(uint32 most, Handle&& handle) noexcept {
        uint32 count = 0;
        Received received;
        while (count < most && received_.TryPop(received)) {
            NetReceiveSlot slot;
            slot.buffer = BufferOf(received.slot);
            slot.address = received.address;
            slot.byteCount = received.byteCount;
            slot.receiveTimeNs = received.receiveTimeNs;
            handle(slot);
            ReturnSlot(received.slot);
            ++count;
        }

        if (count != 0) {
            slotsReturned_.Signal();
        }

        return count;
    }

    // 읽는 쪽만 쓴다. 발행은 아무 때나 읽는다.
    NetStatBlock& Stats() noexcept {
        return stats_;
    }

    uint32 SlotCount() const noexcept {
        return slotCount_;
    }

    // 줄이 비어 있고 멈춰 있을 때, 돌아오지 않은 자리의 수다. 시험이 쓴다.
    uint32 MissingSlotCount() noexcept;

private:
    static constexpr uint32 BatchCount = 64;

    struct Received {
        NetAddress address;
        uint64 receiveTimeNs = 0;
        uint32 byteCount = 0;
        uint32 slot = 0;
    };

    enum class ReadOutcome : uint8 {
        Some,
        Empty,
        Full,
        Failed
    };

    Span<uint8> BufferOf(uint32 slot) noexcept {
        return Span<uint8>(bytes_.Data() + usize{slot} * NetMaxDatagramBytes, NetMaxDatagramBytes);
    }

    void ReturnSlot(uint32 slot) noexcept;

    // 아래는 읽는 쪽이다.
    ReadOutcome ReadBatch() noexcept;
    void ReadUntilAsked() noexcept;
    // desc.work를 부르고 다음까지 기다릴 ms를 돌려준다. 실패하면 Error에 남기고 거짓이다.
    bool RunWork(uint32& timeoutMs) noexcept;
    void WaitForSlots(uint32 timeoutMs) noexcept;
    void FillQueue() noexcept;

    Allocator& allocator_;
    NetSocket* socket_ = nullptr;
    Array<uint8> bytes_;
    uint32 slotCount_ = 0;
    bool isThreaded_ = false;
    bool isRunning_ = false;
    DedicatedLaneLauncher launch_ = nullptr;
    void* launchContext_ = nullptr;
    Result<uint64> (*work_)(void* context, NetStatBlock& stats) noexcept = nullptr;
    void* workContext_ = nullptr;
    BoundedSpscQueue<Received> received_; // 읽는 쪽이 넣는다
    BoundedSpscQueue<uint32> free_;       // 만든 스레드가 넣는다
    platform::Atomic<bool> isAsked_{false};
    platform::Atomic<ErrorCode> error_{ErrorCode::None};
    platform::Atomic<uint64> readThroughNs_{0};
    platform::ManualResetEvent slotsReturned_;
    DedicatedLane lane_;

    // 읽는 쪽의 것이다.
    NetReceiveSlot slots_[BatchCount];
    uint32 held_[BatchCount] = {}; // 꺼냈지만 아직 채우지 않은 자리
    uint32 heldCount_ = 0;
    bool isFull_ = false; // 자리가 없어 읽지 못하고 있다
    NetStatBlock stats_;
};

} // namespace rocks::net
