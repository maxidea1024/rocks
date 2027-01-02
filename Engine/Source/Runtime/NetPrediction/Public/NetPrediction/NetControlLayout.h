#pragma once

#include <Core/Containers/Span.h>
#include <NetBase/NetTick.h>
#include <NetPrediction/NetInputPieces.h>
#include <NetReplication/NetObjectReference.h>

namespace rocks::net {

// 조종하는 묶음의 구성원 하나다.
struct NetControlMember {
    uint8 slot = 0;
    // 이 자리로 받는 입력의 타입이다. NetSchemaTable의 입력 번호 + 1이고, 0이면 입력이 없다. 한쪽이
    // 타입을 먼저 바꾼 동안 다른 모양의 입력을 보내지 않게 한다.
    uint16 input = 0;
    NetObjectReference object{};

    friend constexpr bool operator==(const NetControlMember&,
                                     const NetControlMember&) noexcept = default;
};

// 한 연결이 조종하는 묶음의 구성이다(Docs/Design/GameNetworking 9.17·9.21절). 서버가 정해 Clock
// frame으로 알리고, 클라이언트는 이 차례로 스텝을 돌며 이 자리 번호로 입력을 보낸다.
struct NetControlLayout {
    // 구성이 바뀔 때마다 1 오른다. 한 바퀴 돈다.
    uint8 version = 0;
    uint8 count = 0;
    NetControlMember members[NetMaxInputMembers]{};

    Span<const NetControlMember> Members() const noexcept {
        return Span<const NetControlMember>(members, count);
    }

    friend constexpr bool operator==(const NetControlLayout&,
                                     const NetControlLayout&) noexcept = default;
};

// 마지막으로 받은 Clock이 묶음에 대해 알린 것이다(Docs/Design/GameNetworking 9.22절).
struct NetControlReport {
    // 서버가 마지막으로 돌린 tick이다. 0이면 받은 것이 없거나 조종하는 것이 없다.
    NetTick tick{};
    uint8 version = 0; // 그때의 구성의 번호다
    // 그 Clock이 든 패킷까지 적용하면 묶음의 Predicted 필드가 모두 그 tick의 값이다.
    bool isComplete = false;
    // 그 tick에 모든 구성원이 그 tick의 입력을 썼다.
    bool usedInput = false;
};

} // namespace rocks::net
