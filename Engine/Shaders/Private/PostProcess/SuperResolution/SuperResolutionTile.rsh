// 32 × 32 타일 합성곱의 그룹 공유 저장소와 3 × 3 연산이다(Docs/Design/Renderer 54.2절 6항 — UE
// TSRConvolutionNetwork.ush의 wave 없는 판). 화소마다 half 네 칸짜리 자리 넷(32 KB)이 있다. 한 단계는 "자리에 쓰기 →
// 장벽 → 이웃 읽기"다. 장벽 앞에서 다른 thread가 읽는 자리에는 쓰지 않는다. 타일 밖 이웃은 가장자리 값이다.
//
// 사용 예:
//   SuperResolutionTileStore(0u, thread, value);
//   GroupMemoryBarrierWithGroupSync();
//   const float4 smooth = SuperResolutionTileBlur(0u, thread);
#pragma once

#include "/Engine/Private/PostProcess/SuperResolution/SuperResolutionCommon.rsh"

#if defined(ROCKS_BACKEND_D3D11)
// FXC는 thread 1024개에 임시 register 16개까지를 권한다(성능 권고 — 결과는 같다). 타일 합성곱은 그보다 많이 쓴다.
#pragma warning(disable : 4714)
#endif

groupshared uint2 superResolutionTile[4 * SUPER_RESOLUTION_TILE_SIZE * SUPER_RESOLUTION_TILE_SIZE];

struct SuperResolutionRange {
    float4 minimum;
    float4 maximum;
};

uint SuperResolutionTileIndex(uint slot, int2 thread) {
    const uint side = SUPER_RESOLUTION_TILE_SIZE;
    const uint2 inside = uint2(clamp(thread, int2(0, 0), int2(int(side) - 1, int(side) - 1)));
    return (slot * side + inside.y) * side + inside.x;
}

void SuperResolutionTileStore(uint slot, int2 thread, float4 value) {
    const uint4 bits = f32tof16(value);
    superResolutionTile[SuperResolutionTileIndex(slot, thread)] =
        uint2(bits.x | (bits.y << 16u), bits.z | (bits.w << 16u));
}

float4 SuperResolutionTileLoad(uint slot, int2 thread) {
    const uint2 packed = superResolutionTile[SuperResolutionTileIndex(slot, thread)];
    return f16tof32(uint4(packed.x & 0xFFFFu, packed.x >> 16u, packed.y & 0xFFFFu, packed.y >> 16u));
}

int2 SuperResolutionTileOffset(uint index) {
    return int2(int(index % 3u) - 1, int(index / 3u) - 1);
}

SuperResolutionRange SuperResolutionTileRange(uint slot, int2 thread) {
    SuperResolutionRange range;
    range.minimum = SuperResolutionTileLoad(slot, thread);
    range.maximum = range.minimum;
    [unroll] for (uint index = 0u; index < 9u; ++index) {
        const float4 value = SuperResolutionTileLoad(slot, thread + SuperResolutionTileOffset(index));
        range.minimum = min(range.minimum, value);
        range.maximum = max(range.maximum, value);
    }

    return range;
}

// [1, 2, 1] ÷ 4 를 가로·세로로 건 흐림이다.
float4 SuperResolutionTileBlur(uint slot, int2 thread) {
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll] for (uint index = 0u; index < 9u; ++index) {
        const int2 offset = SuperResolutionTileOffset(index);
        const float weight = (offset.x == 0 ? 0.5 : 0.25) * (offset.y == 0 ? 0.5 : 0.25);
        sum += SuperResolutionTileLoad(slot, thread + offset) * weight;
    }

    return sum;
}

// 가로·세로로 [side, 1, side]를 곱한 합이다. 나누지 않으므로 이웃이 모이면 가운데 값보다 커진다.
float4 SuperResolutionTileWeighted(uint slot, int2 thread, float side) {
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll] for (uint index = 0u; index < 9u; ++index) {
        const int2 offset = SuperResolutionTileOffset(index);
        const float weight = (offset.x == 0 ? 1.0 : side) * (offset.y == 0 ? 1.0 : side);
        sum += SuperResolutionTileLoad(slot, thread + offset) * weight;
    }

    return sum;
}

float4 SuperResolutionTileSum(uint slot, int2 thread) {
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    [unroll] for (uint index = 0u; index < 9u; ++index) {
        sum += SuperResolutionTileLoad(slot, thread + SuperResolutionTileOffset(index));
    }

    return sum;
}

// 총 변동의 크기다: 가운데가 이웃 여덟의 평균에서 벗어난 양이다.
float4 SuperResolutionTileVariation(uint slot, int2 thread) {
    return abs(1.125 * SuperResolutionTileLoad(slot, thread) - SuperResolutionTileSum(slot, thread) / 8.0);
}

// 아홉 값의 가운데 값이다. 열마다 정렬한 뒤 줄마다 고른다.
float4 SuperResolutionTileMedian(uint slot, int2 thread) {
    float4 low[3];
    float4 middle[3];
    float4 high[3];
    [unroll] for (uint column = 0u; column < 3u; ++column) {
        const int x = int(column) - 1;
        const float4 a = SuperResolutionTileLoad(slot, thread + int2(x, -1));
        const float4 b = SuperResolutionTileLoad(slot, thread + int2(x, 0));
        const float4 c = SuperResolutionTileLoad(slot, thread + int2(x, 1));
        low[column] = min(a, min(b, c));
        high[column] = max(a, max(b, c));
        middle[column] = max(min(a, b), min(max(a, b), c));
    }

    const float4 first = max(low[0], max(low[1], low[2]));
    const float4 second = max(min(middle[0], middle[1]), min(max(middle[0], middle[1]), middle[2]));
    const float4 third = min(high[0], min(high[1], high[2]));
    return max(min(first, second), min(max(first, second), third));
}

// 이 thread가 맡은 render 화소다(타일은 가장자리 3 화소씩 겹친다).
int2 SuperResolutionTilePixel(uint3 group, uint3 thread) {
    return int2(group.xy) * SUPER_RESOLUTION_TILE_OUTPUT + int2(thread.xy) - SUPER_RESOLUTION_TILE_OVERSCAN;
}

// 쓰는 화소인가다: 타일 가운데이고 사각형 안이다.
bool SuperResolutionTileWrites(uint3 thread, int2 pixel) {
    const int2 local = int2(thread.xy) - SUPER_RESOLUTION_TILE_OVERSCAN;
    const int2 tile = int2(SUPER_RESOLUTION_TILE_OUTPUT, SUPER_RESOLUTION_TILE_OUTPUT);
    return SuperResolutionInside(local, tile) && SuperResolutionInside(pixel, tsrInputRect.zw);
}
