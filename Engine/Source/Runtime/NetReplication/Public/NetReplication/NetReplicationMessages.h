#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 복제가 제어 흐름으로 보내는 신뢰 메시지의 종류다(첫 byte). NetFirstClientMessageKind(NetSession)
// 이상이고 다른 계층과 겹치지 않아야 한다. 16–31을 복제가 쓴다.
inline constexpr uint8 NetFirstReplicationMessageKind = 16;
inline constexpr uint8 NetLastReplicationMessageKind = 31;

// 레코드와 메시지에 싣는 월드 번호의 부분이다.
inline constexpr uint8 NetWorldEpochMask = 0x0F;
// State·Rpc·Input·Clock frame의 머리에 적는 월드 번호의 폭이다.
inline constexpr uint32 NetWorldEpochBits = 4;

// 한 패킷에 들어가지 않는 객체 레코드 하나다(Docs/Design/GameNetworking 3.7절).
inline constexpr uint8 NetLargeRecordMessageKind = 16;

// 받는 쪽이 객체 하나의 전체 상태를 청한다(6.39절). 상태의 합을 켠 세션에서만 쓴다.
inline constexpr uint8 NetStateRequestMessageKind = 17;
inline constexpr usize NetStateRequestBytes = 6;

// 레벨에 놓인 객체를 번호에 묶는 메시지다(6.51절). 보고만 받는 쪽이 보낸다.
inline constexpr uint8 NetLevelReportMessageKind = 18;
inline constexpr uint8 NetLevelBlockMessageKind = 19;
inline constexpr uint8 NetLevelClosedMessageKind = 20;
inline constexpr uint8 NetLevelReloadMessageKind = 21;

// 한 패킷에 들어가지 않는 신뢰 RPC 하나다(8.17절). 두 쪽이 모두 보낸다.
inline constexpr uint8 NetRpcMessageKind = 22;

struct NetStateRequest {
    // 월드 번호의 하위 4 bit다.
    uint8 worldEpoch = 0;
    NetObjectId object{};
};

// 종류 byte까지 쓴다. buffer는 NetStateRequestBytes여야 한다(아니면 Fatal).
//
// 사용 예:
//   uint8 message[NetStateRequestBytes];
//   WriteStateRequest({.worldEpoch = epoch, .object = id}, Span<uint8>(message));
//   connection.TrySendMessage(Span<const uint8>(message));
ROCKS_NETREPLICATION_API void WriteStateRequest(const NetStateRequest& request,
                                                Span<uint8> buffer) noexcept;

// 종류 byte까지 든 메시지를 읽는다. 종류나 길이가 다르거나 worldEpoch가 4 bit를 넘으면 거짓이다.
// 번호가 지금 있는 객체의 것인지는 보지 않는다.
ROCKS_NETREPLICATION_API bool ReadStateRequest(Span<const uint8> message,
                                               NetStateRequest& target) noexcept;

} // namespace rocks::net
