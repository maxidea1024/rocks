#pragma once

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Crypto/Private/ChannelTestAccess.h>
#include <NetBase/NetStatRegistry.h>
#include <NetTransport/NetConnection.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 연결의 작업을 어떤 방식으로 돌려도 같은지 보는 시험의 도구다(Docs/Design/GameNetworking 7.42절).
namespace rocks::net::detail {

// 연결이 송신 도중에 스스로 끝나는 두 길을 만든다(Docs/Design/GameNetworking 7.35절). 받은 뒤,
// 보내기 바로 앞에 부른다. 받는 일이 뒤에 오면 상대의 ACK가 바꾼 번호를 기준으로 풀린다.
struct NetConnectionTestAccess {
    // 패킷의 번호를 다 썼다.
    static void UseUpNumbers(NetConnection& connection) noexcept {
        crypto::detail::ChannelTestAccess::SetNextCounter(connection.session_.send,
                                                          crypto::DatagramCounterLimit);
        connection.nextNumber_.Store<platform::MemoryOrder::Release>(crypto::DatagramCounterLimit);
    }

    // 다음 패킷을 봉인하지 못한다.
    static void BreakSealing(NetConnection& connection) noexcept {
        crypto::DatagramSealer& sealer = connection.session_.send;
        const uint64 counter = sealer.NextCounter();
        {
            const crypto::DatagramSealer taken = Move(sealer);
            CHECK(!taken.IsEmpty());
        }

        crypto::detail::ChannelTestAccess::SetNextCounter(sealer, counter);
    }
};

} // namespace rocks::net::detail

namespace rocks::net::test {

// 이 블록의 값이 모두 든 값이다. 실제 시간을 잰 것은 실행마다 다르므로 뺀다.
inline uint64 DigestStats(const NetStatBlock& stats, uint64 digest) noexcept {
    for (uint32 index = 0; index < NetStatRegistry::Count(); ++index) {
        const NetStat& stat = NetStatRegistry::At(index);
        if (stat.Scope() != stats.Scope() || &stat == &StatCryptoSealNs ||
            &stat == &StatCryptoOpenNs) {
            continue;
        }

        if (stat.Kind() == NetStatKind::Counter) {
            digest = digest * 31 + stats.Total(stat);
        } else if (stat.Kind() == NetStatKind::Gauge) {
            digest = digest * 31 + platform::BitCast<uint64>(stats.Value(stat));
        } else {
            const NetHistogram values = stats.Distribution(stat);
            digest = digest * 31 + values.Count();
            digest = digest * 31 + platform::BitCast<uint64>(values.Mean());
        }
    }

    return digest;
}

inline uint64 DigestEvents(const NetConnectionEventLog& events, uint64 originNs,
                           uint64 digest) noexcept {
    for (uint32 index = 0; index < events.Count(); ++index) {
        const NetConnectionEvent& event = events.At(index);
        for (const uint64 value : {event.timeNs - originNs, uint64{event.tick}, uint64{event.first},
                                   uint64{event.second}, static_cast<uint64>(event.kind)}) {
            digest = digest * 31 + value;
        }
    }

    return digest;
}

} // namespace rocks::net::test
