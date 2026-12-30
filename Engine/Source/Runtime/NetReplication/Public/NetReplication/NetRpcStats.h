#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>
#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetRpc.h>

// RPC 통계다(Docs/Design/GameNetworking 8.19절). 쪽마다 언제나 맞는 식이 있다.
//   부르는 쪽: called = local + queued + dropped_calls.* + holding(쥔 것)
//   보내는 쪽: enqueued = confirmed + unreliable_sent + dropped.* + 지금 흐름에 있는 것
//   받는 쪽: received = executed + empty + received_dropped.* + 지금 붙잡거나 대기열에 있는 것
namespace rocks::net {

extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcCalled;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcLocal;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcQueued;

extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcEnqueued;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcConfirmed;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcUnreliableSent;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcResent;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcLarge;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcUnresolvedArg;

extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcReceived;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcExecuted;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcEmpty;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcDuplicate;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcRetried;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcDeferredRate;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcEpochSkipped;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcQueueDepth;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcWaiting;
extern ROCKS_NETREPLICATION_API constinit NetStat StatRpcHolding;

// 버린 것을 세는 자리다.
enum class NetRpcStage : uint8 {
    Call,    // 부르는 쪽. rpc.dropped_calls.*
    Send,    // 보내는 쪽. rpc.dropped.*
    Receive, // 받는 쪽. rpc.received_dropped.*
};

// 그 자리에서 나올 수 없는 까닭이면 null이다.
ROCKS_NETREPLICATION_API const NetStat* FindRpcDropStat(NetRpcStage stage,
                                                        NetRpcDrop reason) noexcept;

// stats가 null이면 세지 않는다. 그 자리에서 나올 수 없는 까닭이면 Fatal이다.
ROCKS_NETREPLICATION_API void CountRpcDrop(NetStatBlock* stats, NetRpcStage stage,
                                           NetRpcDrop reason, uint64 count = 1) noexcept;

// TryRegisterNetReplicationStats가 부른다.
Result<void> TryRegisterNetRpcStats() noexcept;

} // namespace rocks::net
