#pragma once

#include <Base/Types.h>

// 기술자 값 목록(플랫폼·타깃 종류·구성 — DescriptorValues.h)의 bit 집합이다(Docs/Design/RocksStrata
// 30.4절 5). 적지 않은 목록(listed == false)은 "조건 없음·모든 값"이고 C#의 null 목록과 같다. 적은
// 목록은 비지 않고 겹치지 않는다(읽기가 거부한다). 순서는 enum 순서다.
//
// 사용 예:
//   if (reference.platforms.Contains(DescriptorPlatform::Windows)) { ... }
namespace rocks {

struct DescriptorValueSet {
    // value의 bit다(enum 값 → 1 << value).
    template <typename Value>
    static constexpr uint32 Bit(Value value) noexcept {
        return 1u << static_cast<uint32>(value);
    }

    // value가 들어 있는가다(적지 않은 목록은 늘 참).
    template <typename Value>
    constexpr bool Contains(Value value) const noexcept {
        return !listed || (bits & Bit(value)) != 0;
    }

    // 적은 값의 bit 묶음이다(listed == false면 0).
    uint32 bits = 0;
    // 기술자에 목록을 적었는가다.
    bool listed = false;
};

} // namespace rocks
