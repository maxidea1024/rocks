#pragma once

#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 복제 객체나 그 부분 하나를 가리킨다. 객체 참조 필드의 상태이고, 한 연결의 양쪽에서 같다
// (Docs/Design/GameNetworking 6.9·6.17절).
struct NetObjectReference {
    // part에서 이 위는 실행 중에 더한 부분이고, 뺀 나머지가 직렬 번호다. 아래는 등록 때의 자리이며
    // 0이 루트다.
    static constexpr uint32 AddedPart = 0x1'0000;

    NetObjectId object{};
    uint32 part = 0;

    constexpr bool IsNull() const noexcept {
        return object.IsNull();
    }

    friend constexpr bool operator==(const NetObjectReference&,
                                     const NetObjectReference&) noexcept = default;
};

} // namespace rocks::net
