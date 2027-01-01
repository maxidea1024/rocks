#pragma once

#include "NetScalarCell.h"

#include <NetReplication/NetValueNode.h>

// 열거형 값을 상태 칸과 옮긴다(Docs/Design/GameNetworking 7.71절). 칸에는 선언한 값을 작은 것부터
// 늘어놓은 표(NetValueNode::choices)의 순번이 들고, flag 묶음이면 값 자체가 든다.
namespace rocks::net::enum_cell {

inline int64 Load(const NetValueNode& node, const uint8* cell) noexcept {
    const uint64 stored = scalar_cell::LoadUnsigned(node.stateSize, cell);
    return node.choices.IsEmpty() ? static_cast<int64>(node.minimum + stored)
                                  : node.choices[static_cast<usize>(stored)];
}

// 표에서 value가 들어갈 자리다. 표의 모든 값보다 크면 표의 크기다.
inline usize PlaceOf(Span<const int64> choices, int64 value) noexcept {
    usize first = 0;
    usize last = choices.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (choices[middle] < value) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first;
}

// 선언하지 않은 값은 EnumReplacementValue로 바꾸고 clamped를 참으로 만든다.
inline void Store(const NetValueNode& node, int64 value, uint8* cell, bool& clamped) noexcept {
    const Span<const int64> choices = node.choices;
    if (choices.IsEmpty()) {
        if (!IsDeclaredEnumValue(*node.enumeration, value)) {
            clamped = true;
            value = EnumReplacementValue(*node.enumeration, value);
        }

        scalar_cell::StoreUnsigned(node.stateSize, cell, static_cast<uint64>(value) - node.minimum);
        return;
    }

    usize place = PlaceOf(choices, value);
    if (place == choices.Size() || choices[place] != value) {
        clamped = true;
        place = PlaceOf(choices, EnumReplacementValue(*node.enumeration, value));
    }

    scalar_cell::StoreUnsigned(node.stateSize, cell, place);
}

} // namespace rocks::net::enum_cell
