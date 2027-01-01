#include <NetSocket/NetMemoryNetwork.h>

#include <Core/Assert.h>
#include <Core/Containers/HashMap.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Sync.h>

#include "NetHeldPacket.h"
#include "NetSocketBackend.h"

namespace rocks::net {
namespace {

// 대기열 상한을 셀 때 datagram마다 더하는 값이다. 빈 datagram이 끝없이 쌓이지 않는다.
constexpr usize QueueOverheadBytes = 64;

// 망에 연 소켓 하나다. 소켓이 갖고 망은 번호로 찾는다. 필드는 망의 mutex가 지킨다.
struct MemoryNode {
    NetHeldPacket* first = nullptr;
    NetHeldPacket* last = nullptr;
    usize queuedBytes = 0;
    uint64 overflowed = 0;
    bool woken = false;
    bool broken = false;
    NetMemorySending sending = NetMemorySending::Open;
    platform::ConditionVariable changed;
};

} // namespace

struct NetMemoryNetwork::State {
    explicit State(const NetMemoryNetworkDesc& desc) noexcept
        : nodes(NetAllocator()), queueBytes(desc.queueBytes), nowNs(desc.startTimeNs) {
    }

    platform::Mutex mutex;
    HashMap<uint32, MemoryNode*> nodes;
    NetHeldPacketPool pool;
    usize queueBytes;
    uint32 nextNode = 1;
    // 시각이 바뀐 횟수다. 기다리는 소켓이 돌아와 시각을 다시 본다.
    uint64 timeChanges = 0;
    platform::Atomic<uint64> nowNs;

    // 빈 번호를 정해 node를 등록한다. requested가 0이면 차례로 매긴다. mutex를 쥐고 부른다.
    Result<uint32> TryAddNode(uint32 requested, MemoryNode& node) noexcept {
        uint32 number = requested;
        if (number == 0) {
            while (nextNode == 0 || nodes.Find(nextNode) != nullptr) {
                ++nextNode;
            }

            number = nextNode++;
        } else if (nodes.Find(number) != nullptr) {
            return Result<uint32>::Failure(ErrorCode::AlreadyExists);
        }

        MemoryNode* const pointer = &node;
        if (auto inserted = nodes.Insert(number, pointer); !inserted) {
            return Result<uint32>::Failure(inserted.Error());
        }

        return Result<uint32>::Success(number);
    }

    void DropQueue(MemoryNode& node) noexcept {
        while (node.first != nullptr) {
            NetHeldPacket* packet = node.first;
            node.first = packet->next;
            pool.Return(*packet);
        }

        node.last = nullptr;
        node.queuedBytes = 0;
    }
};

namespace {

class MemorySocketBackend final : public NetSocketBackend {
public:
    explicit MemorySocketBackend(NetMemoryNetwork::State& network) noexcept : network_(network) {
    }

    ~MemorySocketBackend() noexcept override {
        platform::LockGuard guard(network_.mutex);
        if (number_ != 0) {
            network_.DropQueue(node_);
            network_.nodes.Erase(number_);
        }
    }

    Result<void> TryOpen(uint32 requested) noexcept {
        platform::LockGuard guard(network_.mutex);
        auto number = network_.TryAddNode(requested, node_);
        if (!number) {
            return Result<void>::Failure(number.Error());
        }

        number_ = number.Value();
        return Result<void>::Success();
    }

    Result<NetReceived> Receive(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept override {
        uint32 count = 0;
        bool isDrained = false;
        uint64 bytes = 0;
        uint64 truncated = 0;
        uint64 overflowed = 0;
        {
            platform::LockGuard guard(network_.mutex);
            if (node_.broken) {
                return Result<NetReceived>::Failure(ErrorCode::IoError);
            }

            overflowed = node_.overflowed;
            node_.overflowed = 0;
            while (count < slots.Size() && node_.first != nullptr) {
                NetHeldPacket* packet = node_.first;
                node_.first = packet->next;
                if (node_.first == nullptr) {
                    node_.last = nullptr;
                }

                const usize size = packet->bytes.Size();
                node_.queuedBytes -= size + QueueOverheadBytes;
                NetReceiveSlot& slot = slots[count];
                if (size > slot.buffer.Size()) {
                    ++truncated;
                } else {
                    platform::MemoryCopy(slot.buffer.Data(), packet->bytes.Data(), size);
                    slot.address = packet->address;
                    slot.byteCount = static_cast<uint32>(size);
                    slot.receiveTimeNs = NowNs();
                    bytes += size;
                    ++count;
                }

                network_.pool.Return(*packet);
            }

            isDrained = node_.first == nullptr;
        }

        stats.Add(StatSocketRecvOverflow, overflowed);
        stats.Add(StatSocketRecvTruncated, truncated);
        if (count != 0) {
            stats.Add(StatSocketRecvDatagrams, count);
            stats.Add(StatSocketRecvBytes, bytes);
            stats.Add(StatSocketRecvWireBytes,
                      bytes + uint64{count} * NetWireHeaderBytes(NetAddressKind::Memory));
            stats.Record(StatSocketBatchSize, count);
        }

        return Result<NetReceived>::Success({.count = count, .isDrained = isDrained});
    }

    Result<uint32> Send(Span<const NetSendDatagram> datagrams,
                        NetStatBlock& stats) noexcept override {
        const NetMemorySending sending = Sending();
        if (sending == NetMemorySending::Failing) {
            return Result<uint32>::Failure(ErrorCode::IoError);
        }

        if (sending == NetMemorySending::Blocked) {
            stats.Add(StatSocketSendBlocked);
            return Result<uint32>::Success(0);
        }

        if (sending == NetMemorySending::OnePerCall && datagrams.Size() > 1) {
            stats.Add(StatSocketSendBlocked);
            datagrams = Span<const NetSendDatagram>(datagrams.Data(), 1);
        }

        uint64 sent = 0;
        uint64 bytes = 0;
        for (const NetSendDatagram& datagram : datagrams) {
            if (datagram.address.Kind() == NetAddressKind::Memory) {
                Deliver(datagram);
                ++sent;
                bytes += datagram.bytes.Size();
            }
        }

        stats.Add(StatSocketSendFailed, datagrams.Size() - sent);
        if (sent != 0) {
            stats.Add(StatSocketSentDatagrams, sent);
            stats.Add(StatSocketSentBytes, bytes);
            stats.Add(StatSocketSentWireBytes,
                      bytes + sent * NetWireHeaderBytes(NetAddressKind::Memory));
            stats.Record(StatSocketBatchSize, static_cast<double>(sent));
        }

        return Result<uint32>::Success(static_cast<uint32>(datagrams.Size()));
    }

    Result<NetWaitOutcome> Wait(uint32 timeoutMs) noexcept override {
        platform::LockGuard guard(network_.mutex);
        const uint64 timeChanges = network_.timeChanges;
        while (true) {
            if (node_.woken) {
                node_.woken = false;
                return Result<NetWaitOutcome>::Success(NetWaitOutcome::Woken);
            }

            if (node_.broken) {
                return Result<NetWaitOutcome>::Failure(ErrorCode::IoError);
            }

            if (node_.first != nullptr) {
                return Result<NetWaitOutcome>::Success(NetWaitOutcome::Readable);
            }

            // 까닭 없이 깬 뒤 처음 제한 시간으로 다시 기다려도 된다. 이 대기의 시간 제한은 멈춤을
            // 막는 용도이고 메모리 소켓의 시각은 가상 시각이다.
            if (timeoutMs == 0 || network_.timeChanges != timeChanges ||
                node_.changed.Wait(network_.mutex, timeoutMs) == platform::WaitResult::TimedOut) {
                return Result<NetWaitOutcome>::Success(NetWaitOutcome::TimedOut);
            }
        }
    }

    void Wake() noexcept override {
        {
            platform::LockGuard guard(network_.mutex);
            node_.woken = true;
        }

        node_.changed.NotifyAll();
    }

    Result<void> Rebind() noexcept override {
        platform::LockGuard guard(network_.mutex);
        auto number = network_.TryAddNode(0, node_);
        if (!number) {
            return Result<void>::Failure(number.Error());
        }

        network_.nodes.Erase(number_);
        network_.DropQueue(node_);
        node_.broken = false;
        node_.sending =
            node_.sending == NetMemorySending::Failing ? NetMemorySending::Open : node_.sending;
        number_ = number.Value();
        return Result<void>::Success();
    }

    NetAddress LocalAddress() const noexcept override {
        return NetAddress::Memory(number_);
    }

    uint64 NowNs() const noexcept override {
        return network_.nowNs.Load<platform::MemoryOrder::Relaxed>();
    }

private:
    NetMemorySending Sending() noexcept {
        platform::LockGuard guard(network_.mutex);
        return node_.broken ? NetMemorySending::Failing : node_.sending;
    }

    void Deliver(const NetSendDatagram& datagram) noexcept {
        platform::LockGuard guard(network_.mutex);
        MemoryNode* const* found = network_.nodes.Find(datagram.address.Number());
        if (found == nullptr) {
            return; // 없는 노드로 보낸 것은 UDP처럼 사라진다.
        }

        MemoryNode& target = **found;
        const usize cost = datagram.bytes.Size() + QueueOverheadBytes;
        NetHeldPacket* packet = target.queuedBytes + cost > network_.queueBytes
                                    ? nullptr
                                    : network_.pool.Take(LocalAddress(), datagram.bytes);
        if (packet == nullptr) {
            ++target.overflowed;
            return;
        }

        if (target.last == nullptr) {
            target.first = packet;
        } else {
            target.last->next = packet;
        }

        target.last = packet;
        target.queuedBytes += cost;
        target.changed.NotifyAll();
    }

    NetMemoryNetwork::State& network_;
    MemoryNode node_;
    uint32 number_ = 0;
};

} // namespace

NetMemoryNetwork::NetMemoryNetwork() noexcept = default;

NetMemoryNetwork::~NetMemoryNetwork() noexcept {
    ROCKS_ASSERT(!state_ || state_->nodes.IsEmpty());
}

Result<void> NetMemoryNetwork::TryInitialize(const NetMemoryNetworkDesc& desc) noexcept {
    if (state_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto state = UniquePtr<State>::TryMake(NetAllocator(), desc);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    return Result<void>::Success();
}

uint64 NetMemoryNetwork::NowNs() const noexcept {
    return state_ ? state_->nowNs.Load<platform::MemoryOrder::Relaxed>() : 0;
}

void NetMemoryNetwork::SetTime(uint64 nowNs) noexcept {
    if (!state_) {
        return;
    }

    platform::LockGuard guard(state_->mutex);
    if (nowNs <= state_->nowNs.Load<platform::MemoryOrder::Relaxed>()) {
        return;
    }

    state_->nowNs.Store<platform::MemoryOrder::Relaxed>(nowNs);
    ++state_->timeChanges;
    state_->nodes.ForEach(
        [](const uint32&, MemoryNode*& node) noexcept { node->changed.NotifyAll(); });
}

void NetMemoryNetwork::Advance(uint64 elapsedNs) noexcept {
    SetTime(NowNs() + elapsedNs);
}

bool NetMemoryNetwork::BreakSocket(const NetAddress& address) noexcept {
    if (!state_ || address.Kind() != NetAddressKind::Memory) {
        return false;
    }

    platform::LockGuard guard(state_->mutex);
    MemoryNode* const* found = state_->nodes.Find(address.Number());
    if (found == nullptr) {
        return false;
    }

    (*found)->broken = true;
    (*found)->changed.NotifyAll();
    return true;
}

bool NetMemoryNetwork::SetSending(const NetAddress& address, NetMemorySending sending) noexcept {
    if (!state_ || address.Kind() != NetAddressKind::Memory) {
        return false;
    }

    platform::LockGuard guard(state_->mutex);
    MemoryNode* const* found = state_->nodes.Find(address.Number());
    if (found == nullptr) {
        return false;
    }

    (*found)->sending = sending;
    return true;
}

Result<UniquePtr<NetSocketBackend>> TryOpenMemorySocket(NetMemoryNetwork& network,
                                                        uint32 node) noexcept {
    using Opened = Result<UniquePtr<NetSocketBackend>>;
    if (!network.state_) {
        return Opened::Failure(ErrorCode::NotReady);
    }

    auto socket = UniquePtr<MemorySocketBackend>::TryMake(NetAllocator(), *network.state_);
    if (!socket) {
        return Opened::Failure(socket.Error());
    }

    if (auto opened = socket.Value()->TryOpen(node); !opened) {
        return Opened::Failure(opened.Error());
    }

    return Opened::Success(UniquePtr<NetSocketBackend>(Move(socket.Value())));
}

} // namespace rocks::net
