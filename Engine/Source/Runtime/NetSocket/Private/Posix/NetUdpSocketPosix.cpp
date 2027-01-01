#include <Base/NumericLimits.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>

#include "../NetSockaddr.h"
#include "../NetSocketBackend.h"
#include "../NetSocketLog.h"
#include "../NetSocketOptions.h"
#include "NetUdpPlatform.h"
#include "SocketApi.h"

namespace rocks::net {
namespace {

constexpr int InvalidDescriptor = -1;
// 시스템 호출 한 번에 넘기는 datagram 수다. 자리는 모두 stack에 둔다.
constexpr usize MessageBatchCount = 32;
// 수신 호출 하나가 건너뛰는 오류의 상한이다.
constexpr uint32 MaxSkippedErrors = 64;
constexpr int MaxPollMs = NumericLimits<int>::Max();

bool IsWouldBlock(int error) noexcept {
    return error == EAGAIN || error == EWOULDBLOCK || error == ENOBUFS;
}

// 소켓 자체를 더 쓸 수 없는 오류다. 나머지는 datagram 하나나 상대 하나의 문제다.
bool IsSocketDead(int error) noexcept {
    return error == EBADF || error == ENOTSOCK || error == EFAULT || error == ENOTCONN;
}

ErrorCode BindErrorCode(int error) noexcept {
    switch (error) {
    case EADDRINUSE:
        return ErrorCode::AlreadyExists;
    case EACCES:
    case EPERM:
        return ErrorCode::PermissionDenied;
    default:
        return ErrorCode::IoError;
    }
}

bool PrepareDescriptor(int descriptor) noexcept {
    const int flags = fcntl(descriptor, F_GETFL, 0);
    return flags >= 0 && fcntl(descriptor, F_SETFL, flags | O_NONBLOCK) == 0 &&
           fcntl(descriptor, F_SETFD, FD_CLOEXEC) == 0;
}

// 닫을 책임이 있는 descriptor다.
class Descriptor {
public:
    Descriptor() noexcept = default;

    ~Descriptor() noexcept {
        Reset(InvalidDescriptor);
    }

    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;

    int Get() const noexcept {
        return value_;
    }

    void Reset(int value) noexcept {
        if (value_ != InvalidDescriptor) {
            close(value_);
        }

        value_ = value;
    }

    int Release() noexcept {
        const int value = value_;
        value_ = InvalidDescriptor;
        return value;
    }

private:
    int value_ = InvalidDescriptor;
};

class UdpSocketPosix final : public NetSocketBackend {
public:
    explicit UdpSocketPosix(const NetSocketDesc& desc) noexcept : desc_(desc) {
    }

    Result<void> Open() noexcept {
        int ends[2] = {InvalidDescriptor, InvalidDescriptor};
        if (pipe(ends) != 0) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        wakeReader_.Reset(ends[0]);
        wakeWriter_.Reset(ends[1]);
        if (!PrepareDescriptor(ends[0]) || !PrepareDescriptor(ends[1])) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        return OpenSocket(desc_.bindAddress.IsValid() ? desc_.bindAddress.Port() : desc_.port);
    }

    Result<NetReceived> Receive(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept override {
        // 잘려서 버린 자리는 뒤의 것을 당겨 채우므로, 한 묶음을 모두 버리면 다시 받는다. 긴 것만
        // 쏟아져도 돌아오도록 횟수를 막는다.
        for (uint32 attempt = 0; attempt < MaxSkippedErrors && !slots.IsEmpty(); ++attempt) {
            const usize count = slots.Size() < MessageBatchCount ? slots.Size() : MessageBatchCount;
            auto received = ReceiveBatch(slots.Left(count), stats);
            if (!received) {
                return Result<NetReceived>::Failure(received.Error());
            }

            const ReceivedBatch batch = received.Value();
            if (batch.kept != 0 || !batch.any) {
                return Result<NetReceived>::Success(
                    {.count = batch.kept, .isDrained = batch.isDrained});
            }
        }

        return Result<NetReceived>::Success({});
    }

    Result<uint32> Send(Span<const NetSendDatagram> datagrams,
                        NetStatBlock& stats) noexcept override {
        usize processed = 0;
        while (processed < datagrams.Size()) {
            const usize left = datagrams.Size() - processed;
            const usize count = left < MessageBatchCount ? left : MessageBatchCount;
            bool blocked = false;
            auto batch = SendBatch(datagrams.Slice(processed, count), blocked, stats);
            if (!batch) {
                return batch;
            }

            processed += batch.Value();
            if (blocked) {
                stats.Add(StatSocketSendBlocked);
                break;
            }
        }

        return Result<uint32>::Success(static_cast<uint32>(processed));
    }

    Result<NetWaitOutcome> Wait(uint32 timeoutMs) noexcept override {
        pollfd entries[] = {{wakeReader_.Get(), POLLIN, 0}, {socket_.Get(), POLLIN, 0}};
        const bool infinite = timeoutMs == platform::InfiniteTimeout;
        const uint64 startMs = platform::MonotonicMilliseconds();
        while (true) {
            int remaining = -1;
            if (!infinite) {
                const uint64 elapsed = platform::MonotonicMilliseconds() - startMs;
                const uint64 rest = elapsed < timeoutMs ? timeoutMs - elapsed : 0;
                remaining =
                    rest < static_cast<uint64>(MaxPollMs) ? static_cast<int>(rest) : MaxPollMs;
            }

            const int ready = poll(entries, 2, remaining);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue; // signal이 끼어들었다. 남은 시간을 다시 잰다.
                }

                return Result<NetWaitOutcome>::Failure(ErrorCode::IoError);
            }

            if (ready == 0) {
                return Result<NetWaitOutcome>::Success(NetWaitOutcome::TimedOut);
            }

            if (entries[0].revents != 0) {
                char drained[MessageBatchCount];
                while (read(wakeReader_.Get(), drained, sizeof(drained)) > 0) {
                }

                return Result<NetWaitOutcome>::Success(NetWaitOutcome::Woken);
            }

            return (entries[1].revents & POLLNVAL) != 0
                       ? Result<NetWaitOutcome>::Failure(ErrorCode::IoError)
                       : Result<NetWaitOutcome>::Success(NetWaitOutcome::Readable);
        }
    }

    void Wake() noexcept override {
        // pipe가 차 있으면 이미 깨울 신호가 있다.
        const char signal = 1;
        while (write(wakeWriter_.Get(), &signal, sizeof(signal)) < 0 && errno == EINTR) {
        }
    }

    Result<void> Rebind() noexcept override {
        return OpenSocket(0);
    }

    NetAddress LocalAddress() const noexcept override {
        return localAddress_;
    }

    uint64 NowNs() const noexcept override {
        return platform::MonotonicNanoseconds();
    }

private:
    struct ReceivedBatch {
        uint32 kept = 0;
        // 하나라도 읽었는지(모두 버렸을 수 있다).
        bool any = false;
        // 소켓이 빈 것을 보았는지다. 덜 채운 묶음은 오류로 멈춘 것일 수 있어 다시 읽어 본다.
        bool isDrained = false;
    };

    // signal(EINTR)과 이전 송신의 ICMP 오류(ECONNREFUSED 등)는 읽으면 지워지므로 건너뛴다. 오류가
    // 이어져도 Wake와 종료가 듣도록 횟수를 막는다.
    int ReceiveSkippingErrors(Span<msghdr> messages, Span<usize> sizes) noexcept {
        for (uint32 attempt = 0; attempt < MaxSkippedErrors; ++attempt) {
            const int received = ReceiveMessages(socket_.Get(), messages, sizes);
            if (received >= 0 || IsWouldBlock(errno) || IsSocketDead(errno)) {
                return received;
            }
        }

        return 0;
    }

    Result<ReceivedBatch> ReceiveBatch(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept {
        msghdr messages[MessageBatchCount];
        iovec buffers[MessageBatchCount];
        sockaddr_storage sources[MessageBatchCount];
        alignas(cmsghdr) uint8 controls[MessageBatchCount][UdpControlBytes];
        usize sizes[MessageBatchCount];
        for (usize index = 0; index < slots.Size(); ++index) {
            buffers[index] = {slots[index].buffer.Data(), slots[index].buffer.Size()};
            messages[index] = {};
            messages[index].msg_name = &sources[index];
            messages[index].msg_namelen = sizeof(sources[index]);
            messages[index].msg_iov = &buffers[index];
            messages[index].msg_iovlen = 1;
            messages[index].msg_control = controls[index];
            messages[index].msg_controllen = UdpControlBytes;
        }

        const int received = ReceiveSkippingErrors(Span<msghdr>(messages, slots.Size()),
                                                   Span<usize>(sizes, slots.Size()));
        if (received <= 0) {
            if (received < 0 && IsSocketDead(errno)) {
                Log::Error(LogNetSocket, "Receiving from a socket failed with {Error}", errno);
                return Result<ReceivedBatch>::Failure(ErrorCode::IoError);
            }

            return Result<ReceivedBatch>::Success(
                {.isDrained = received < 0 && IsWouldBlock(errno)});
        }

        const uint64 nowNs = NowNs();
        ReceivedBatch result;
        result.any = true;
        uint64 bytes = 0;
        uint64 headerBytes = 0;
        for (usize index = 0; index < static_cast<usize>(received); ++index) {
            uint32 total = 0;
            if (ReadOverflowTotal(messages[index], total)) {
                stats.Add(StatSocketRecvOverflow, total - overflowTotal_);
                overflowTotal_ = total;
            }

            if ((messages[index].msg_flags & MSG_TRUNC) != 0) {
                stats.Add(StatSocketRecvTruncated);
                continue;
            }

            // 버린 자리가 있으면 이 datagram을 앞의 빈자리로 옮긴다. buffer도 자리째 바꾼다.
            if (index != result.kept) {
                const Span<uint8> free = slots[result.kept].buffer;
                slots[result.kept].buffer = slots[index].buffer;
                slots[index].buffer = free;
            }

            NetReceiveSlot& slot = slots[result.kept++];
            slot.address = FromSockaddr(reinterpret_cast<const sockaddr*>(&sources[index]));
            slot.byteCount = static_cast<uint32>(sizes[index]);
            slot.receiveTimeNs = nowNs;
            bytes += sizes[index];
            headerBytes += NetWireHeaderBytes(slot.address.Kind());
        }

        if (result.kept != 0) {
            stats.Add(StatSocketRecvDatagrams, result.kept);
            stats.Add(StatSocketRecvBytes, bytes);
            stats.Add(StatSocketRecvWireBytes, bytes + headerBytes);
            stats.Record(StatSocketBatchSize, result.kept);
        }

        return Result<ReceivedBatch>::Success(result);
    }

    // 처리한 개수를 돌려준다. 송신 버퍼가 차서 멈췄으면 blocked를 세운다.
    Result<uint32> SendBatch(Span<const NetSendDatagram> datagrams, bool& blocked,
                             NetStatBlock& stats) noexcept {
        msghdr messages[MessageBatchCount];
        iovec buffers[MessageBatchCount];
        NetSockaddr targets[MessageBatchCount];
        usize count = 0;
        for (const NetSendDatagram& datagram : datagrams) {
            if (!ToSockaddr(datagram.address, family_, targets[count])) {
                break; // 앞의 것까지 보낸 뒤 아래에서 이 하나를 센다.
            }

            buffers[count] = {const_cast<uint8*>(datagram.bytes.Data()), datagram.bytes.Size()};
            messages[count] = {};
            messages[count].msg_name = targets[count].Get();
            messages[count].msg_namelen = targets[count].length;
            messages[count].msg_iov = &buffers[count];
            messages[count].msg_iovlen = 1;
            ++count;
        }

        if (count == 0) {
            stats.Add(StatSocketSendFailed);
            return Result<uint32>::Success(1);
        }

        int sent = 0;
        do {
            sent = SendMessages(socket_.Get(), Span<msghdr>(messages, count));
        } while (sent < 0 && errno == EINTR);

        if (sent < 0) {
            if (IsWouldBlock(errno)) {
                blocked = true;
                return Result<uint32>::Success(0);
            }

            if (IsSocketDead(errno)) {
                Log::Error(LogNetSocket, "Sending to a socket failed with {Error}", errno);
                return Result<uint32>::Failure(ErrorCode::IoError);
            }

            // 첫 datagram만의 실패다. 그 하나를 세고 다음으로 간다.
            stats.Add(StatSocketSendFailed);
            return Result<uint32>::Success(1);
        }

        uint64 bytes = 0;
        uint64 headerBytes = 0;
        for (usize index = 0; index < static_cast<usize>(sent); ++index) {
            bytes += datagrams[index].bytes.Size();
            headerBytes += NetWireHeaderBytes(datagrams[index].address.Kind());
        }

        stats.Add(StatSocketSentDatagrams, static_cast<uint64>(sent));
        stats.Add(StatSocketSentBytes, bytes);
        stats.Add(StatSocketSentWireBytes, bytes + headerBytes);
        stats.Record(StatSocketBatchSize, sent);
        return Result<uint32>::Success(static_cast<uint32>(sent));
    }

    Result<void> OpenSocket(uint16 port) noexcept {
        const bool any = !desc_.bindAddress.IsValid();
        const bool v4 = desc_.bindAddress.Kind() == NetAddressKind::Ipv4;
        Descriptor opened;
        int family = v4 ? AF_INET : AF_INET6;
        int error = OpenFamily(opened, family, any, port);
        if (error != 0 && any && error != EADDRINUSE && error != EACCES && error != EPERM) {
            // IPv6이 꺼진 환경이다.
            family = AF_INET;
            error = OpenFamily(opened, family, true, port);
        }

        if (error != 0) {
            Log::Error(LogNetSocket, "Opening a UDP socket on port {Port} failed with {Error}",
                       port, error);
            return Result<void>::Failure(BindErrorCode(error));
        }

        NetSockaddr bound;
        bound.length = sizeof(bound.storage);
        if (getsockname(opened.Get(), bound.Get(), &bound.length) != 0) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        socket_.Reset(opened.Release());
        family_ = family;
        overflowTotal_ = 0;
        localAddress_ = FromSockaddr(bound.Get());
        Log::Info(LogNetSocket, "Opened UDP socket on {Address}", localAddress_);
        return Result<void>::Success();
    }

    // 실패하면 errno 값, 성공하면 0이다.
    int OpenFamily(Descriptor& opened, int family, bool any, uint16 port) noexcept {
        opened.Reset(socket(family, SOCK_DGRAM, IPPROTO_UDP));
        if (opened.Get() == InvalidDescriptor || !PrepareDescriptor(opened.Get())) {
            return errno;
        }

        // IPv6 소켓은 주소를 정하지 않았을 때만 IPv4도 받는다.
        const int onlyV6 = any ? 0 : 1;
        if (family == AF_INET6 &&
            setsockopt(opened.Get(), IPPROTO_IPV6, IPV6_V6ONLY, &onlyV6, sizeof(onlyV6)) != 0) {
            return errno;
        }

        if (desc_.reusePort && !EnablePortSharing(opened.Get())) {
            return errno;
        }

        if (!DisableFragmentation(opened.Get(), family)) {
            Log::Warning(LogNetSocket, "Disabling IP fragmentation failed with {Error}", errno);
        }

        EnableOverflowReports(opened.Get());
        ApplyBufferSize(opened.Get(), SO_RCVBUF, desc_.receiveBufferBytes);
        ApplyBufferSize(opened.Get(), SO_SNDBUF, desc_.sendBufferBytes);

        NetSockaddr address;
        const NetAddress wildcard = family == AF_INET ? NetAddress::Ipv4(Ipv4Bytes{}, port)
                                                      : NetAddress::Ipv6(Ipv6Bytes{}, port);
        const NetAddress bound = any ? wildcard : desc_.bindAddress.WithPort(port);
        if (!ToSockaddr(bound, family, address)) {
            return EAFNOSUPPORT;
        }

        if (bind(opened.Get(), address.Get(), address.length) != 0) {
            return errno;
        }

        ApplyLanOptions(opened.Get(), family, desc_);
        return 0;
    }

    static void ApplyBufferSize(int descriptor, int option, uint32 bytes) noexcept {
        if (bytes == 0) {
            return;
        }

        const int wanted = static_cast<int>(bytes);
        (void)setsockopt(descriptor, SOL_SOCKET, option, &wanted, sizeof(wanted));
        int granted = 0;
        socklen_t length = sizeof(granted);
        if (getsockopt(descriptor, SOL_SOCKET, option, &granted, &length) == 0 &&
            UsableBufferBytes(granted) < wanted) {
            // Linux는 net.core.rmem_max·wmem_max로 자른다. 서버 운영자가 올려야 한다.
            Log::Warning(LogNetSocket,
                         "The OS limited a socket buffer to {Granted} of {Wanted} bytes", granted,
                         wanted);
        }
    }

    NetSocketDesc desc_;
    Descriptor socket_;
    Descriptor wakeReader_;
    Descriptor wakeWriter_;
    NetAddress localAddress_;
    int family_ = AF_INET6;
    // OS가 알린 누적 버림 수의 마지막 값이다. 받는 스레드만 쓴다.
    uint32 overflowTotal_ = 0;
};

} // namespace

Result<UniquePtr<NetSocketBackend>> TryOpenUdpSocket(const NetSocketDesc& desc) noexcept {
    using Opened = Result<UniquePtr<NetSocketBackend>>;
    if (desc.reusePort && !SupportsPortSharing()) {
        return Opened::Failure(ErrorCode::Unsupported);
    }

    auto socket = UniquePtr<UdpSocketPosix>::TryMake(NetAllocator(), desc);
    if (!socket) {
        return Opened::Failure(socket.Error());
    }

    if (auto opened = socket.Value()->Open(); !opened) {
        return Opened::Failure(opened.Error());
    }

    return Opened::Success(UniquePtr<NetSocketBackend>(Move(socket.Value())));
}

} // namespace rocks::net
