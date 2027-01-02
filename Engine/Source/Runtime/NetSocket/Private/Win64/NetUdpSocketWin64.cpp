#include <NetBase/NetMemory.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>

#include "../NetSockaddr.h"
#include "../NetSocketBackend.h"
#include "../NetSocketLog.h"
#include "../NetSocketOptions.h"
#include "SocketApi.h"

namespace rocks::net {
namespace {

constexpr DWORD WakeEventIndex = 0;
constexpr DWORD ReadEventIndex = 1;
constexpr DWORD EventCount = 2;
// 수신 호출 하나가 건너뛰는 오류의 상한이다. 넘으면 돌아가서, 오류가 이어져도 Wake와 종료가 듣는다.
constexpr uint32 MaxSkippedErrors = 64;

// 소켓 자체를 더 쓸 수 없는 오류다. 나머지는 datagram 하나나 상대 하나의 문제다.
bool IsSocketDead(int error) noexcept {
    return error == WSAENOTSOCK || error == WSANOTINITIALISED || error == WSAEINVAL ||
           error == WSAESHUTDOWN;
}

ErrorCode BindErrorCode(int error) noexcept {
    switch (error) {
    case WSAEADDRINUSE:
        return ErrorCode::AlreadyExists;
    case WSAEACCES:
        return ErrorCode::PermissionDenied;
    default:
        return ErrorCode::IoError;
    }
}

bool SetIntOption(SOCKET socket, int level, int option, int value) noexcept {
    return setsockopt(socket, level, option, reinterpret_cast<const char*>(&value),
                      sizeof(value)) == 0;
}

// OS 소켓과 그 읽기 event다. 다시 열기를 소켓 하나의 교체로 만들기 위해 묶는다.
class SocketHandle {
public:
    SocketHandle() noexcept = default;

    ~SocketHandle() noexcept {
        if (socket_ != INVALID_SOCKET) {
            closesocket(socket_);
        }

        if (readEvent_ != WSA_INVALID_EVENT) {
            WSACloseEvent(readEvent_);
        }
    }

    SocketHandle(const SocketHandle&) = delete;
    SocketHandle& operator=(const SocketHandle&) = delete;

    void Exchange(SocketHandle& other) noexcept {
        const SOCKET socket = socket_;
        const WSAEVENT readEvent = readEvent_;
        const int family = family_;
        socket_ = other.socket_;
        readEvent_ = other.readEvent_;
        family_ = other.family_;
        other.socket_ = socket;
        other.readEvent_ = readEvent;
        other.family_ = family;
    }

    // 실패하면 WSA 오류 번호, 성공하면 0이다.
    int Open(const NetSocketDesc& desc, uint16 port) noexcept {
        const bool any = !desc.bindAddress.IsValid();
        const bool v4 = desc.bindAddress.Kind() == NetAddressKind::Ipv4;
        int error = OpenFamily(desc, v4 ? AF_INET : AF_INET6, any, port);
        if (error != 0 && any && error != WSAEADDRINUSE && error != WSAEACCES) {
            // IPv6이 꺼진 환경이다.
            Close();
            error = OpenFamily(desc, AF_INET, true, port);
        }

        return error;
    }

    SOCKET Socket() const noexcept {
        return socket_;
    }

    WSAEVENT ReadEvent() const noexcept {
        return readEvent_;
    }

    int Family() const noexcept {
        return family_;
    }

private:
    void Close() noexcept {
        SocketHandle closing;
        Exchange(closing);
    }

    int OpenFamily(const NetSocketDesc& desc, int family, bool any, uint16 port) noexcept {
        family_ = family;
        socket_ = WSASocketW(family, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0,
                             WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        if (socket_ == INVALID_SOCKET) {
            return WSAGetLastError();
        }

        // IPv6 소켓은 주소를 정하지 않았을 때만 IPv4도 받는다.
        if (family == AF_INET6 && !SetIntOption(socket_, IPPROTO_IPV6, IPV6_V6ONLY, any ? 0 : 1)) {
            return WSAGetLastError();
        }

        // 다른 프로세스가 같은 포트를 가로채지 못하게 한다.
        (void)SetIntOption(socket_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);

        // 상대 포트가 닫혔다는 ICMP를 수신 오류로 돌려주지 않게 한다.
        BOOL reportReset = FALSE;
        DWORD returned = 0;
        (void)WSAIoctl(socket_, SIO_UDP_CONNRESET, &reportReset, sizeof(reportReset), nullptr, 0,
                       &returned, nullptr, nullptr);

        const bool v4Kept = SetIntOption(socket_, IPPROTO_IP, IP_DONTFRAGMENT, 1);
        const bool v6Kept =
            family == AF_INET6 && SetIntOption(socket_, IPPROTO_IPV6, IPV6_DONTFRAG, 1);
        if (!v4Kept && !v6Kept) {
            Log::Warning(LogNetSocket, "Disabling IP fragmentation failed with {Error}",
                         WSAGetLastError());
        }

        ApplyBufferSize(SO_RCVBUF, desc.receiveBufferBytes);
        ApplyBufferSize(SO_SNDBUF, desc.sendBufferBytes);

        NetSockaddr address;
        const NetAddress bound = any ? AnyAddress(family, port) : desc.bindAddress.WithPort(port);
        if (!ToSockaddr(bound, family, address) ||
            bind(socket_, address.Get(), address.length) != 0) {
            return WSAGetLastError();
        }

        ApplyLanOptions(socket_, family, desc);
        readEvent_ = WSACreateEvent();
        if (readEvent_ == WSA_INVALID_EVENT || WSAEventSelect(socket_, readEvent_, FD_READ) != 0) {
            return WSAGetLastError();
        }

        return 0;
    }

    static NetAddress AnyAddress(int family, uint16 port) noexcept {
        return family == AF_INET ? NetAddress::Ipv4(Ipv4Bytes{}, port)
                                 : NetAddress::Ipv6(Ipv6Bytes{}, port);
    }

    void ApplyBufferSize(int option, uint32 bytes) noexcept {
        if (bytes != 0 && !SetIntOption(socket_, SOL_SOCKET, option, static_cast<int>(bytes))) {
            Log::Warning(LogNetSocket,
                         "Setting a socket buffer of {Bytes} bytes failed with {Error}", bytes,
                         WSAGetLastError());
        }
    }

    SOCKET socket_ = INVALID_SOCKET;
    WSAEVENT readEvent_ = WSA_INVALID_EVENT;
    int family_ = AF_INET6;
};

class UdpSocketWin64 final : public NetSocketBackend {
public:
    explicit UdpSocketWin64(const NetSocketDesc& desc) noexcept : desc_(desc) {
    }

    ~UdpSocketWin64() noexcept override {
        if (wakeEvent_ != nullptr) {
            CloseHandle(wakeEvent_);
        }
    }

    Result<void> Open() noexcept {
        if (!api_.IsReady()) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (wakeEvent_ == nullptr) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        return OpenHandle(desc_.bindAddress.IsValid() ? desc_.bindAddress.Port() : desc_.port);
    }

    Result<NetReceived> Receive(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept override {
        if (slots.IsEmpty()) {
            return Result<NetReceived>::Success({}); // 읽지 않고 알림만 내리면 다시 오르지 않는다
        }

        // 읽기 전에 내린다. 수신 호출이 알림을 다시 켜므로, 남은 것이 있거나 뒤에 도착하면 다시
        // 올라간다.
        WSAResetEvent(handle_.ReadEvent());
        uint32 count = 0;
        bool isDrained = false;
        uint32 skipped = 0;
        uint64 bytes = 0;
        while (count < slots.Size() && skipped < MaxSkippedErrors) {
            NetReceiveSlot& slot = slots[count];
            WSABUF buffer;
            buffer.buf = reinterpret_cast<char*>(slot.buffer.Data());
            buffer.len = static_cast<ULONG>(slot.buffer.Size());
            NetSockaddr source;
            source.length = sizeof(source.storage);
            DWORD received = 0;
            DWORD flags = 0;
            if (WSARecvFrom(handle_.Socket(), &buffer, 1, &received, &flags, source.Get(),
                            &source.length, nullptr, nullptr) == 0) {
                slot.address = FromSockaddr(source.Get());
                slot.byteCount = received;
                bytes += received;
                ++count;
                continue;
            }

            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) {
                isDrained = true;
                break;
            }

            if (error == WSAEMSGSIZE) {
                stats.Add(StatSocketRecvTruncated);
            } else if (IsSocketDead(error)) {
                Log::Error(LogNetSocket, "Receiving from a socket failed with {Error}", error);
                return Result<NetReceived>::Failure(ErrorCode::IoError);
            }

            // 그 밖(WSAECONNRESET·WSAENETRESET 등)은 이전 송신의 ICMP 오류다. datagram이 아니다.
            ++skipped;
        }

        if (count != 0) {
            const uint64 nowNs = NowNs();
            uint64 headerBytes = 0;
            for (NetReceiveSlot& slot : slots.Left(count)) {
                slot.receiveTimeNs = nowNs;
                headerBytes += NetWireHeaderBytes(slot.address.Kind());
            }

            stats.Add(StatSocketRecvDatagrams, count);
            stats.Add(StatSocketRecvBytes, bytes);
            stats.Add(StatSocketRecvWireBytes, bytes + headerBytes);
            stats.Record(StatSocketBatchSize, count);
        }

        return Result<NetReceived>::Success({.count = count, .isDrained = isDrained});
    }

    Result<uint32> Send(Span<const NetSendDatagram> datagrams,
                        NetStatBlock& stats) noexcept override {
        uint32 processed = 0;
        uint64 sent = 0;
        uint64 bytes = 0;
        uint64 headerBytes = 0;
        for (const NetSendDatagram& datagram : datagrams) {
            NetSockaddr target;
            if (!ToSockaddr(datagram.address, handle_.Family(), target)) {
                stats.Add(StatSocketSendFailed);
                ++processed;
                continue;
            }

            WSABUF buffer;
            buffer.buf = const_cast<char*>(reinterpret_cast<const char*>(datagram.bytes.Data()));
            buffer.len = static_cast<ULONG>(datagram.bytes.Size());
            DWORD written = 0;
            if (WSASendTo(handle_.Socket(), &buffer, 1, &written, 0, target.Get(), target.length,
                          nullptr, nullptr) == 0) {
                ++sent;
                bytes += datagram.bytes.Size();
                headerBytes += NetWireHeaderBytes(datagram.address.Kind());
                ++processed;
                continue;
            }

            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK || error == WSAENOBUFS) {
                stats.Add(StatSocketSendBlocked);
                break;
            }

            if (error == WSAENOTSOCK || error == WSANOTINITIALISED) {
                Log::Error(LogNetSocket, "Sending to a socket failed with {Error}", error);
                return Result<uint32>::Failure(ErrorCode::IoError);
            }

            stats.Add(StatSocketSendFailed);
            ++processed;
        }

        if (sent != 0) {
            stats.Add(StatSocketSentDatagrams, sent);
            stats.Add(StatSocketSentBytes, bytes);
            stats.Add(StatSocketSentWireBytes, bytes + headerBytes);
            stats.Record(StatSocketBatchSize, static_cast<double>(sent));
        }

        return Result<uint32>::Success(processed);
    }

    Result<NetWaitOutcome> Wait(uint32 timeoutMs) noexcept override {
        const HANDLE events[EventCount] = {wakeEvent_, handle_.ReadEvent()};
        static_assert(platform::InfiniteTimeout == INFINITE);
        switch (WaitForMultipleObjects(EventCount, events, FALSE, timeoutMs)) {
        case WAIT_OBJECT_0 + WakeEventIndex:
            return Result<NetWaitOutcome>::Success(NetWaitOutcome::Woken);
        case WAIT_OBJECT_0 + ReadEventIndex:
            return Result<NetWaitOutcome>::Success(NetWaitOutcome::Readable);
        case WAIT_TIMEOUT:
            return Result<NetWaitOutcome>::Success(NetWaitOutcome::TimedOut);
        default:
            return Result<NetWaitOutcome>::Failure(ErrorCode::IoError);
        }
    }

    void Wake() noexcept override {
        SetEvent(wakeEvent_);
    }

    Result<void> Rebind() noexcept override {
        return OpenHandle(0);
    }

    NetAddress LocalAddress() const noexcept override {
        return localAddress_;
    }

    uint64 NowNs() const noexcept override {
        return platform::MonotonicNanoseconds();
    }

private:
    Result<void> OpenHandle(uint16 port) noexcept {
        SocketHandle opened;
        if (const int error = opened.Open(desc_, port); error != 0) {
            Log::Error(LogNetSocket, "Opening a UDP socket on port {Port} failed with {Error}",
                       port, error);
            return Result<void>::Failure(BindErrorCode(error));
        }

        NetSockaddr bound;
        bound.length = sizeof(bound.storage);
        if (getsockname(opened.Socket(), bound.Get(), &bound.length) != 0) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        handle_.Exchange(opened);
        localAddress_ = FromSockaddr(bound.Get());
        Log::Info(LogNetSocket, "Opened UDP socket on {Address}", localAddress_);
        return Result<void>::Success();
    }

    // 소켓보다 오래 살아야 하므로 먼저 선언한다.
    SocketApiScope api_;
    NetSocketDesc desc_;
    SocketHandle handle_;
    NetAddress localAddress_;
    HANDLE wakeEvent_ = nullptr;
};

} // namespace

Result<UniquePtr<NetSocketBackend>> TryOpenUdpSocket(const NetSocketDesc& desc) noexcept {
    using Opened = Result<UniquePtr<NetSocketBackend>>;
    if (desc.reusePort) {
        return Opened::Failure(ErrorCode::Unsupported);
    }

    auto socket = UniquePtr<UdpSocketWin64>::TryMake(NetAllocator(), desc);
    if (!socket) {
        return Opened::Failure(socket.Error());
    }

    if (auto opened = socket.Value()->Open(); !opened) {
        return Opened::Failure(opened.Error());
    }

    return Opened::Success(UniquePtr<NetSocketBackend>(Move(socket.Value())));
}

} // namespace rocks::net
