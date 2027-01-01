#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetStatBlock.h>
#include <NetSocket/NetSocket.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>

namespace rocks::net {

class NetConnection;
class NetSendBacklog;

// 이보다 짧은 멈춤은 통계에만 남기고 연결 이벤트와 로그에는 적지 않는다.
inline constexpr uint64 NetLoggedStallNs = 1'000'000'000;
// 봉인한 keep-alive 하나의 자리다.
inline constexpr usize NetLanePingRoom = 64;

struct NetLaneKeepAliveDesc {
    uint32 maxConnections = 0;
    // 게임 스레드가 이만큼 보내지 않으면 나서고, 그 뒤로 이 간격마다 보낸다. 0이 아니다.
    uint32 intervalMs = 0;
    // 멈춘 지 이만큼 지나면 보내지 않는다.
    uint32 limitMs = 0;
    NetSocket* socket = nullptr;
    platform::Mutex* gate = nullptr; // 봉인, backlog, 소켓 송신, 살릴 목록을 지킨다
    NetSendBacklog* backlog = nullptr;
};

// 거둔 것이다. 멈추지 않았으면 pingCount가 0이다.
struct NetLaneKeepAliveReport {
    uint64 stallNs = 0;
    uint32 connectionCount = 0;
    uint64 pingCount = 0;
};

// 게임 스레드가 멈춘 동안 수신 lane이 연결을 살린다(Docs/Design/GameNetworking 7.53절). lane은
// 게임 스레드가 문 안에서 따로 적어 둔 목록만 보고, 문은 기다리지 않고 잡아 본다.
class NetLaneKeepAlive {
public:
    NetLaneKeepAlive() noexcept;

    // lane을 돌리기 앞에 한 번 부른다. 오류: OutOfMemory.
    Result<void> TryInitialize(const NetLaneKeepAliveDesc& desc) noexcept;

    // 아래 셋은 게임 스레드가 부른다.

    // lane이 보낸 수를 연결의 통계로 거두고, 서버가 받은 열린 연결로 목록을 다시 쓴다. 문을 쥐고
    // 부른다. 목록에 든 연결은 NetConnection::isKept_가 참이고, 그동안 없애지 않는다.
    NetLaneKeepAliveReport Rewrite(Span<UniquePtr<NetConnection>> connections,
                                   uint64 nowNs) noexcept;

    // 송신이 끝났다. 문을 놓기 바로 앞에 부른다.
    void NoteSent(uint64 nowNs) noexcept {
        sentNs_.Store<platform::MemoryOrder::Release>(nowNs);
    }

    // 게임 스레드가 돌고 있다. 받기나 보내기의 끝에 부른다.
    void NoteActive(uint64 nowNs) noexcept {
        activeNs_.Store<platform::MemoryOrder::Release>(nowNs);
    }

    // lane이 바퀴마다 부른다. 때가 되었으면 보내고, 다음에 부를 때까지의 ns를 돌려준다(1 이상,
    // 간격 이하). 오류는 소켓의 것이다.
    Result<uint64> Run(NetStatBlock& stats) noexcept;

private:
    static constexpr uint32 BatchCount = 64;

    struct Kept {
        NetConnection* connection = nullptr;
        NetAddress address;
        uint32 remoteIndex = 0;
    };

    Result<void> SendPings(NetStatBlock& stats) noexcept;

    NetLaneKeepAliveDesc desc_;
    uint64 intervalNs_ = 0;
    platform::Atomic<uint64> sentNs_{0};
    platform::Atomic<uint64> activeNs_{0};
    Array<Kept> kept_; // 문이 지킨다

    // lane의 것이다.
    uint64 triedNs_ = 0;
    NetSendDatagram sends_[BatchCount];
    NetConnection* senders_[BatchCount] = {};
    uint8 bytes_[BatchCount][NetLanePingRoom];
};

} // namespace rocks::net
