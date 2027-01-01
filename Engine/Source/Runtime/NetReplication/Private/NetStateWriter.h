#pragma once

#include "NetSendOrder.h"
#include "NetSumReferences.h"
#include "NetTokenWriter.h"

#include <NetBase/NetStatBlock.h>
#include <NetReplication/NetRpcMeter.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerReplication.h>

namespace rocks::net {

// 연결 하나에 상태를 쓰는 동안의 것이다(Docs/Design/GameNetworking 7.35절). 함께 도는 작업마다
// 하나이고, 어느 연결의 것도 아니다. 다음 연결을 쓰기 시작하면 앞의 것은 뜻이 없다.
struct NetStateWriter {
    NetStateWriter(const NetServerReferences& shared, NamePool* names) noexcept;

    // 패킷 하나를 할당 없이 쓰게 한다. 보낼 순서의 자리는 연결이 아는 객체를 따라 늘린다
    // (NetServerReplication::TryReserveQueues). 오류: OutOfMemory.
    Result<void> TryInitialize(uint32 schemas, uint32 maxTokens, const NetRpcMeter& rpcs) noexcept;

    NetTokenWriter tokens;
    // 연결 하나의 Rest를 보내는 순서다. 연결 하나의 패킷을 이어서 쓰므로 하나로 된다.
    NetSendQueue queue;
    // queue가 어느 연결의 어느 패스의 것인지다. 연결이 0이면 다시 만든다.
    uint32 queueConnection = 0;
    uint32 queueRevision = 0;
    // 이 frame에 실은 것이다.
    Array<NetServerReplication::Written> records;
    Array<NetRpcOutbox::Written> calls;
    // 이 frame의 쪽지다(NetStateNotes.h).
    Array<uint8> notes;
    // 지금 쓰는 레코드의 부분이다. 언제나 NetMaxObjectParts개이고, 객체가 없는 부분의 것은 뜻이
    // 없다.
    Array<NetServerReplication::WrittenPart> parts;
    // 지금 쓰는 레코드의 것이다. 되돌린 레코드는 세지 않는다.
    NetServerReplication::DeltaCounts delta{};
    // 필드의 합을 구하는 자리다.
    Array<uint8> sums;
    NetSumReferences sumReferences;
    // 이 작업이 센 것이다. 게임 스레드가 더하고 비운다(NetServerReplication::TakeCounts).
    NetStatBlock stats;
    Array<NetSchemaTraffic> traffic;
    bool hasTraffic = false; // traffic이 비어 있지 않다
    NetRpcSentCounts sentCalls;
};

} // namespace rocks::net
