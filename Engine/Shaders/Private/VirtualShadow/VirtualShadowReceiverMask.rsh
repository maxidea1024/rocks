// 받는 곳 mask의 bit를 다루는 함수다(Docs/Design/VirtualShadows 4.3·10.10절). 방향광의 맵은 페이지마다 가로세로 8칸(한
// 칸은 16 texel)의 bit를 word 둘에 갖는다. 화면이 읽는 칸만 켠다. 자원을 읽지 않으므로 어디서나 include할 수 있다.
#pragma once

#include "/Engine/Shared/VirtualShadowLayout.h"

// 페이지 안의 칸 사각형(끝을 포함)의 bit다. bit의 번호는 y × 8 + x다.
uint2 VirtualShadowMaskBits(uint2 low, uint2 high) {
    const uint row = (2u << high.x) - (1u << low.x);
    uint2 bits = uint2(0u, 0u);
    [loop] for (uint y = low.y; y <= high.y; ++y) {
        const uint shifted = row << ((y & 3u) * VirtualShadowMaskCells);
        bits |= y < 4u ? uint2(shifted, 0u) : uint2(0u, shifted);
    }

    return bits;
}

// 8 × 8칸의 mask를 가로세로 반으로 줄여(네 칸의 OR) 위 페이지의 네 조각 가운데 page의 자리에 놓는다.
uint2 ReduceVirtualShadowMask(uint2 mask, uint2 page) {
    uint reduced = 0u;
    [loop] for (uint y = 0u; y < 4u; ++y) {
        const uint word = y < 2u ? mask.x : mask.y;
        const uint rows = (word >> (16u * (y & 1u))) & 0xFFFFu;
        const uint pairs = (rows | (rows >> 8u)) & 0xFFu;
        const uint joined = pairs | (pairs >> 1u);
        const uint bits =
            (joined & 1u) | ((joined >> 1u) & 2u) | ((joined >> 2u) & 4u) | ((joined >> 3u) & 8u);
        reduced |= bits << (8u * y + 4u * (page.x & 1u));
    }

    return (page.y & 1u) == 0u ? uint2(reduced, 0u) : uint2(0u, reduced);
}
