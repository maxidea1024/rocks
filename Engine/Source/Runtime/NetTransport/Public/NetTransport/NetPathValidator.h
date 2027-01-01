#pragma once

#include <NetBase/NetAddress.h>
#include <NetBase/NetWatchedTime.h>

namespace rocks::net {

// 상대가 새 주소로 옮겼는지 확인한다(Docs/Design/GameNetworking 3.10절). 다른 주소에서 유효한
// 패킷이 오면 그 주소로 난수를 보내고, 같은 난수가 그 주소에서 돌아와야 옮긴 것으로 본다. 경로
// 중간에서 패킷을 가로채 다른 주소로 다시 보낸 것은 답하지 못한다.
//
// 확인 전에는 그 주소에서 받은 byte보다 많이 보내지 않는다(남의 주소를 쏘는 데 쓰이지 않게).
class ROCKS_NETTRANSPORT_API NetPathValidator {
public:
    // 확인 중인 주소인지다.
    bool IsCandidate(const NetAddress& address) const noexcept {
        return active_ && address_ == address;
    }

    // 새 후보로 바꾼다. nonce는 0이 아닌 난수다. 확인하던 것은 버린다. 보내는 간격은 nowNs로,
    // 그만둘 시한은 watched로 잰다.
    void Begin(const NetAddress& address, uint64 nonce, uint64 nowNs,
               NetWatchedTime watched) noexcept;

    // 후보에게서 받은 byte를 더한다.
    void AddReceived(usize byteCount) noexcept {
        receivedBytes_ += byteCount;
    }

    // 지금 byteCount byte의 확인 패킷을 보내야 하면 센 뒤 참이다.
    bool TakeProbe(uint64 nowNs, usize byteCount) noexcept;

    // 이 후보에게 다른 것을 byteCount byte 보내도 되면 센 뒤 참이다.
    bool TrySpend(const NetAddress& address, usize byteCount) noexcept;

    // 답이 없어 그만둘 때가 됐으면 후보를 버리고 참이다.
    bool TakeExpired(NetWatchedTime watched) noexcept;

    // address에서 난수가 돌아왔다. 맞으면 후보를 끝내고 참이다.
    bool Accept(const NetAddress& address, uint64 nonce) noexcept;

    bool IsActive() const noexcept {
        return active_;
    }

    const NetAddress& Address() const noexcept {
        return address_;
    }

    uint64 Nonce() const noexcept {
        return nonce_;
    }

private:
    NetAddress address_;
    uint64 nonce_ = 0;
    uint64 nextNs_ = 0;
    NetWatchedTime begin_;
    usize receivedBytes_ = 0;
    usize sentBytes_ = 0;
    uint32 probeCount_ = 0;
    bool active_ = false;
};

} // namespace rocks::net
