#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 이어진 인스턴스의 구간 하나다. 셰이더가 읽는 배치이고, Shared/InstanceRunLayout.h와 같은지는
// InstanceRunBatcher.cpp가 static_assert로 묶는다.
struct InstanceRun {
    // 묶음 하나의 인스턴스 수다.
    static constexpr uint32 BatchSize = 64;
    // rows와 묶음의 word에서 수가 차지하는 아래 bit다.
    static constexpr uint32 CountBits = 7;
    static constexpr uint32 CountMask = (1u << CountBits) - 1u;
    // payloadAndPrefix에서 앞선 인스턴스 수가 차지하는 아래 bit다.
    static constexpr uint32 PrefixBits = 6;
    static constexpr uint32 PrefixMask = (1u << PrefixBits) - 1u;
    // 행과 payload가 넘지 못하는 값과, 목록 하나의 구간 수다.
    static constexpr uint32 MaxRow = (1u << (32u - CountBits)) - 1u;
    static constexpr uint32 MaxPayload = (1u << (32u - PrefixBits)) - 1u;
    static constexpr uint32 MaxRuns = 1u << (32u - CountBits);

    uint32 rows = 0;
    uint32 payloadAndPrefix = 0;
    uint32 mask = 0;

    // GPU Scene의 첫 행이다.
    constexpr uint32 FirstRow() const noexcept {
        return rows >> CountBits;
    }

    constexpr uint32 Count() const noexcept {
        return rows & CountMask;
    }

    constexpr uint32 Payload() const noexcept {
        return payloadAndPrefix >> PrefixBits;
    }

    // 같은 묶음의 앞선 구간들이 가진 인스턴스 수다.
    constexpr uint32 Prefix() const noexcept {
        return payloadAndPrefix & PrefixMask;
    }
};

} // namespace rocks::render
