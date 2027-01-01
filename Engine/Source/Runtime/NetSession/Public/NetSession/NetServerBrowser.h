#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetReadWatch.h>
#include <NetBase/NetStatBlock.h>
#include <NetSession/NetServerStatus.h>
#include <NetSocket/NetSocket.h>

namespace rocks::net {

inline constexpr uint16 NetDefaultGamePort = 7777;

struct NetServerBrowserDesc {
    // LAN을 찾을 때 묻는 포트의 범위다(net.lan.port, net.lan.port_count). 메모리 망에서는 노드
    // 번호의 범위다.
    uint16 lanPort = NetDefaultGamePort;
    uint16 lanPortCount = 8;
    // 답을 기다리는 시간이다.
    uint32 timeoutMs = 2'000;
    // 있으면 OS 소켓 대신 이 망에 묻는다. browser보다 오래 산다.
    NetMemoryNetwork* memoryNetwork = nullptr;
};

struct NetFoundServer {
    // 글은 콜백 동안만 유효하다.
    const NetServerStatus& status;
    NetAddress address;
    // 묻고 답이 오기까지다. 그 답을 읽기 앞에 이쪽이 멈춰 있었고 다시 물은 것에도 답이 없었으면
    // 멈춘 시간이 섞여 있다.
    uint64 rttNs = 0;
};

class NetServerBrowserHandler {
public:
    // 답이 왔다. LAN 찾기에서는 서버마다 한 번이다. 이 안에서 browser의 다른 함수를 불러도 되지만
    // Update는 안 된다.
    virtual void OnServerFound(uint32 query, const NetFoundServer& server) noexcept = 0;

    // 질의가 끝났다. 찾은 서버 수가 0이면 답이 없었다. Cancel한 질의에는 불리지 않는다.
    virtual void OnQueryFinished(uint32 query, uint32 serverCount) noexcept = 0;

protected:
    ~NetServerBrowserHandler() = default;
};

// 서버의 상태를 묻고 LAN에서 서버를 찾는다(Docs/Design/GameNetworking 5.9절). 접속과 무관한 소켓을
// 쓰므로 게임 중에도, 서버 없이도 된다.
//
// 사용 예:
//   NetServerBrowser browser;
//   if (auto ready = browser.TryInitialize({}, screen); !ready) { return ready; }
//   auto query = browser.TrySearchLan();
//   // frame마다. 결과는 OnServerFound로 온다.
//   (void)browser.Update();
//
// 답은 인증되지 않았다. 같은 망의 누구나 꾸밀 수 있으므로 여기서 얻은 공개키로 접속하는 것은 개발과
// LAN에만 쓴다. 한 스레드에서 쓴다.
class ROCKS_NETSESSION_API NetServerBrowser {
public:
    NetServerBrowser() noexcept;
    ~NetServerBrowser() noexcept;

    NetServerBrowser(const NetServerBrowser&) = delete;
    NetServerBrowser& operator=(const NetServerBrowser&) = delete;

    // 소켓을 연다. 한 번만 부른다(두 번째는 AlreadyExists). handler는 browser보다 오래 산다. 오류:
    // 포트 수나 시한이 0이거나 범위가 65535를 넘으면 InvalidArgument, 소켓을 하나도 열지 못하면
    // NetSocket::TryOpen의 것, OutOfMemory.
    Result<void> TryInitialize(const NetServerBrowserDesc& desc,
                               NetServerBrowserHandler& handler) noexcept;

    // 서버 하나를 묻는다. 첫 답에서 끝난다. 돌려주는 번호는 0이 아니다. 오류: 초기화 전이거나
    // 주소가 비었으면 InvalidArgument, 그 주소 체계의 소켓이 없으면 Unsupported, 난수 실패는
    // DependencyFailed, OutOfMemory.
    Result<uint32> TryQuery(const NetAddress& address) noexcept;

    // 켜져 있는 망마다 물어 시한까지 답을 모은다. 이 기계의 서버도 찾는다. 오류: TryQuery와 같고,
    // 망 목록을 얻지 못하면 IoError.
    Result<uint32> TrySearchLan() noexcept;

    // 더 기다리지 않는다. 모르는 번호면 아무것도 하지 않는다.
    void Cancel(uint32 query) noexcept;

    // 온 답을 읽고, 다시 보내고, 시한이 지난 질의를 끝낸다. frame마다 부른다. 오류는 소켓을 더 쓸
    // 수 없을 때(IoError)뿐이다.
    Result<void> Update() noexcept;

    uint32 PendingCount() const noexcept;

private:
    static constexpr uint32 SocketCount = 2;
    static constexpr uint32 AttemptCount = 4;

    struct Attempt {
        uint64 nonce = 0;
        uint64 sentNs = 0;
    };

    struct Found {
        uint64 instance = 0;
        crypto::ChannelPublicKey key;
    };

    // 이쪽이 멈췄다 풀린 뒤에 읽은 답이다. 왕복 시간이 틀리므로 다시 물은 것의 답을 기다린다.
    struct Held {
        Found server;
        NetAddress address;
        uint64 rttNs = 0;
        Array<uint8> reply{NetAllocator()};
    };

    struct Query {
        uint32 id = 0;
        bool searchesLan = false;
        bool finished = false;
        bool cancelled = false;
        NetWatchedTime startedAt;
        uint32 sentCount = 0;
        Attempt attempts[AttemptCount];
        Array<NetAddress> targets{NetAllocator()};
        Array<Found> found{NetAllocator()};
        Array<Held> held{NetAllocator()}; // 모두 found에도 있다
    };

    struct Buffers;

    bool IsReady() const noexcept {
        return handler_ != nullptr;
    }

    uint64 NowNs() const noexcept;
    NetSocket* SocketFor(const NetAddress& address) noexcept;
    Result<void> TryAddLanTargets(Array<NetAddress>& targets) const noexcept;
    Result<uint32> TryStart(UniquePtr<Query> query) noexcept;
    Result<void> SendDue(Query& query, uint64 nowNs) noexcept;
    // 온 것을 읽는다. 다 비웠으면 참을 돌려준다.
    Result<bool> Receive(NetSocket& socket, bool isAfterStall) noexcept;
    void HandleReply(const NetReceiveSlot& slot, bool isAfterStall) noexcept;
    static bool TryHold(Query& query, const Found& server, const NetReceiveSlot& slot,
                        uint64 rttNs) noexcept;
    void Report(Query& query, const NetFoundServer& server) noexcept;
    // 더 기다리지 않는다. 들고 있던 것을 알리고 질의를 끝낸다.
    void Finish(Query& query) noexcept;

    NetServerBrowserDesc desc_;
    NetServerBrowserHandler* handler_ = nullptr;
    // OS 소켓은 IPv4와 IPv6을 따로 연다. IPv4 broadcast를 dual-stack 소켓으로 보내는 것은 OS마다
    // 다르다. 메모리 망에서는 첫 칸만 쓴다.
    UniquePtr<NetSocket> sockets_[SocketCount];
    UniquePtr<Buffers> buffers_;
    NetStatBlock lane_;
    NetReadWatch reads_;
    Array<UniquePtr<Query>> queries_{NetAllocator()};
    uint32 nextId_ = 1;
};

} // namespace rocks::net
