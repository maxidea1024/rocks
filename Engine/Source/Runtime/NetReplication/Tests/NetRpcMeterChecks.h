#pragma once

#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetRpcStats.h>

// RPC마다 센 것(NetRpcMeter)의 합이 통계와 같은지 본다. RPC 시험의 등식(IsBalanced)이 함께
// 부르므로, 한쪽만 세는 자리가 생기면 그 길을 지나는 시험이 실패한다.
namespace rocks::net::test {

inline bool DropsAgree(const NetRpcMeter& meter, const NetStatBlock& stats, NetRpcStage stage,
                       uint64& unknown) noexcept {
    bool agree = true;
    unknown = 0;
    for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
        const auto reason = static_cast<NetRpcDrop>(why);
        const NetStat* stat = FindRpcDropStat(stage, reason);
        const uint64 total = stat != nullptr ? stats.Total(*stat) : 0;
        const uint64 known = meter.SumDrops(stage, reason);
        agree = agree && known <= total;
        unknown += total - known;
    }

    return agree;
}

// 보내는 쪽은 언제나 어떤 RPC인지 안다.
inline bool SendsAgree(const NetRpcMeter& meter, const NetStatBlock& stats) noexcept {
    uint64 unknown = 0;
    return DropsAgree(meter, stats, NetRpcStage::Send, unknown) && unknown == 0 &&
           meter.Sum(NetRpcTally::Enqueued) == stats.Total(StatRpcEnqueued) &&
           meter.Sum(NetRpcTally::Confirmed) == stats.Total(StatRpcConfirmed) &&
           meter.Sum(NetRpcTally::UnreliableSent) == stats.Total(StatRpcUnreliableSent) &&
           meter.Sum(NetRpcTally::Resent) <= stats.Total(StatRpcResent);
}

// 받는 쪽은 빈 순번과, 없는 객체처럼 어떤 RPC인지 모르고 버린 것만 통계에 더 있다.
inline bool ReceivesAgree(const NetRpcMeter& meter, const NetStatBlock& stats) noexcept {
    uint64 unknown = 0;
    return DropsAgree(meter, stats, NetRpcStage::Receive, unknown) &&
           meter.Sum(NetRpcTally::Executed) == stats.Total(StatRpcExecuted) &&
           stats.Total(StatRpcReceived) - meter.Sum(NetRpcTally::Received) ==
               stats.Total(StatRpcEmpty) + unknown;
}

} // namespace rocks::net::test
