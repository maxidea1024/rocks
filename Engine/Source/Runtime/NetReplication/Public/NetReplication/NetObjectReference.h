#pragma once

#include <NetReplication/NetObjectId.h>

namespace rocks::net {

// 복제 객체나 그 부분 하나를 가리킨다. 객체 참조 필드의 상태이고, 한 연결의 양쪽에서 같다
// (Docs/Design/GameNetworking 6.9·6.17절).
//
// 복제하지 않지만 레벨에 저장된 객체도 가리킨다(배치 참조 — 6.58절). 그때 object는 null이고 part는
// 이쪽의 이름표(NetPlacedNames)의 번호다. 이 번호는 두 쪽이 다르다.
struct NetObjectReference {
    // part에서 이 위는 실행 중에 더한 부분이고, 뺀 나머지가 직렬 번호다. 아래는 등록 때의 자리이며
    // 0이 루트다.
    static constexpr uint32 AddedPart = 0x1'0000;

    NetObjectId object{};
    uint32 part = 0;

    constexpr bool IsNull() const noexcept {
        return object.IsNull() && part == 0;
    }

    // 복제 객체의 번호로 가리킨다.
    constexpr bool IsNumbered() const noexcept {
        return !object.IsNull();
    }

    // 레벨에 저장된 객체를 이름으로 가리킨다.
    constexpr bool IsPlaced() const noexcept {
        return object.IsNull() && part != 0;
    }

    friend constexpr bool operator==(const NetObjectReference&,
                                     const NetObjectReference&) noexcept = default;
};

} // namespace rocks::net
