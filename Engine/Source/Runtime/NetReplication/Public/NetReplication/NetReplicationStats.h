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
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplUnchanged;
extern ROCKS_NETREPLICATION_API constinit NetStat StatReplMissedDirty;

// 모듈이 시작할 때 한 번 부른다. 오류는 NetStatRegistry::TryRegister와 같다.
ROCKS_NETREPLICATION_API Result<void> TryRegisterNetReplicationStats() noexcept;

} // namespace rocks::net
