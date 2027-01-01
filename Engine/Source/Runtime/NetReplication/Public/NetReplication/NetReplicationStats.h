#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>

namespace rocks::net {

// 복제 통계다(Docs/Design/GameNetworking 10.3절).
extern ROCKS_NETREPLICATION_API constinit NetStat StatQuantizeClamped;
extern ROCKS_NETREPLICATION_API constinit NetStat StatQuantizeRejected;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplObjects;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDirtyObjects;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplQuantized;
// 그 가운데 작업이 담은 것이다. 나머지는 게임 스레드가 했다.
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplQuantizedShared;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplUnchanged;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplMissedDirty;

// 보내는 쪽이다.
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplRecordsSent;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplOversize;
// 갱신에 쓴 NetDelta 필드다(7.75절). 패킷에 들지 않아 되돌린 것도 센다.
extern ROCKS_NETREPLICATION_API constinit NetStat StatDeltaPartial;
extern ROCKS_NETREPLICATION_API constinit NetStat StatDeltaWhole;
extern ROCKS_NETREPLICATION_API constinit NetStat StatDeltaUnitsSkipped;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLargeRecords;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLargeWaiting;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDeferred;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplSlotsAwaitingReuse;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplTokens;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplTokenBytes;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplTokensFull;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplPlacedNames;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplPlacedNamesFull;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplResyncRequests;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLevelBlocks;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLevelBlockPending;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplUntouchedObjects;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLevelReports;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLevelLateBinds;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplLevelReloads;

// 받는 쪽이다.
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplCreated;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDestroyed;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplCreateReplaced;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDestroyUnknown;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDestroyIgnored;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplEpochSkipped;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplApplyRetry;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplApplyRejected;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplApplyDropped;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplEntriesSkipped;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplInitialOverwritten;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplSuppressedNotifications;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplFinishFailed;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplPreviousLost;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDetached;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplDetachedUnfinished;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplChecksumMismatch;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplUnresolvedRefs;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplWaitingParent;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplAssetWaiting;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplAssetFailed;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplCompanions;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplClientWrites;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplStaleBlockRecords;

// 모듈이 시작할 때 한 번 부른다. 오류는 NetStatRegistry::TryRegister와 같다.
ROCKS_NETREPLICATION_API Result<void> TryRegisterNetReplicationStats() noexcept;

} // namespace rocks::net
