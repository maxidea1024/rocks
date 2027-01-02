#pragma once

#include <Core/Containers/Span.h>
#include <NetPrediction/NetInputPieces.h>
#include <NetReplication/NetObjectReference.h>

namespace rocks::net {

// 조종하는 묶음의 구성원 하나다.
struct NetControlMember {
    uint8 slot = 0;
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
};

} // namespace rocks::net
