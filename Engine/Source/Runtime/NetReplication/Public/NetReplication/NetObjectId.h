#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 한 연결의 양쪽이 같은 복제 객체를 가리키는 번호다(Docs/Design/GameNetworking 6.1절). 권한 쪽이
// 정한다. index는 자리이고, 자리를 다시 쓸 때마다 generation이 오른다. index 0은 null이다.
//
// 참조와 생성 레코드는 둘 다 싣고, 갱신과 파괴 레코드는 index만 싣는다.
struct NetObjectId {
    static constexpr uint32 IndexBits = 24;
    static constexpr uint32 GenerationBits = 8;
    static constexpr uint32 MaxIndex = (uint32{1} << IndexBits) - 1;

    uint32 value = 0;

    constexpr NetObjectId() noexcept = default;

    constexpr NetObjectId(uint32 index, uint8 generation) noexcept
        : value(index | uint32{generation} << IndexBits) {
    }

    constexpr uint32 Index() const noexcept {
        return value & MaxIndex;
    }

    constexpr uint8 Generation() const noexcept {
        return static_cast<uint8>(value >> IndexBits);
    }

    constexpr bool IsNull() const noexcept {
        return Index() == 0;
    }

    friend constexpr bool operator==(NetObjectId, NetObjectId) noexcept = default;
};

} // namespace rocks::net
