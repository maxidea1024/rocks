#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>

namespace rocks::net {

// 시간이 지나면 차는 몫이다. 처음에는 가득 차 있다.
class ROCKS_NETTRANSPORT_API NetTokenBucket {
public:
    // 하나를 쓴다. 없으면 거짓이다. nowNs는 0이 아니다. perSecond와 burst는 부를 때마다 같은 값을
    // 준다.
    bool Take(uint64 nowNs, uint32 perSecond, uint32 burst) noexcept;

private:
    float tokens_ = 0.0F;
    uint64 updatedNs_ = 0; // 0이면 가득 찬 것으로 본다
};

// 연결 없이 온 datagram을 주소 prefix(IPv4 /32, IPv6 /64)마다 초당 몇 개까지 받을지 정한다.
// handshake와 상태 질의가 쓴다(Docs/Design/GameNetworking 3.12·5.9절).
//
// 고정 크기 표다. 서로 다른 prefix가 자리를 나눌 수 있으나, 자리는 비밀 seed로 정해지므로 상대가
// 남의 자리를 고를 수 없다. 한 스레드에서 쓴다.
class ROCKS_NETTRANSPORT_API NetPrefixLimiter {
public:
    NetPrefixLimiter() noexcept;

    // 한 번만 부른다. 오류: 0이 있으면 InvalidArgument, OutOfMemory, 난수 실패는
    // DependencyFailed.
    Result<void> TryInitialize(uint32 perSecond, uint32 burst) noexcept;

    // address의 몫에서 하나를 쓴다. 다 썼으면 거짓이다.
    bool Take(const NetAddress& address, uint64 nowNs) noexcept;

private:
    static constexpr uint32 SlotCount = 4096;

    Array<NetTokenBucket> slots_;
    HashSeed seed_;
    uint32 perSecond_ = 0;
    uint32 burst_ = 0;
};

} // namespace rocks::net
