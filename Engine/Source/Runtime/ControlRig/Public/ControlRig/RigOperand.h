#pragma once

#include <Base/Types.h>

namespace rocks {

// 값이 들어 있는 표다.
enum class RigOperandTable : uint8 {
    // 로드할 때 정해지는 값이다. 읽기만 한다.
    Constant = 0,
    // 노드의 결과다.
    Work = 1,
    // rig의 변수다.
    Variable = 2,
    // 가리키는 것이 없다. 반복의 쓰지 않는 결과에만 쓴다.
    None = 3
};

// 명령이 읽거나 쓰는 값 하나를 가리킨다. 위의 두 bit가 표이고 나머지가 표 안의 번호다. 프로그램에
// bits를 그대로 적는다.
struct RigOperand {
    static constexpr uint32 IndexBits = 30;
    static constexpr uint32 MaxIndex = (1u << IndexBits) - 1;

    uint32 bits = static_cast<uint32>(RigOperandTable::None) << IndexBits;

    static constexpr RigOperand Make(RigOperandTable table, uint32 index) noexcept {
        return RigOperand{(static_cast<uint32>(table) << IndexBits) | index};
    }

    constexpr RigOperandTable Table() const noexcept {
        return static_cast<RigOperandTable>(bits >> IndexBits);
    }

    constexpr uint32 Index() const noexcept {
        return bits & MaxIndex;
    }

    constexpr bool IsNone() const noexcept {
        return Table() == RigOperandTable::None;
    }

    friend constexpr bool operator==(RigOperand, RigOperand) noexcept = default;
};

} // namespace rocks
