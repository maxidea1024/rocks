#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 복제가 제어 흐름으로 보내는 신뢰 메시지의 종류다(첫 byte). NetFirstClientMessageKind(NetSession)
// 이상이고 다른 계층과 겹치지 않아야 한다. 16–31을 복제가 쓴다.
inline constexpr uint8 NetFirstReplicationMessageKind = 16;
inline constexpr uint8 NetLastReplicationMessageKind = 31;

// 한 패킷에 들어가지 않는 객체 레코드 하나다(Docs/Design/GameNetworking 3.7절).
inline constexpr uint8 NetLargeRecordMessageKind = 16;

} // namespace rocks::net
