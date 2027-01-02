// 그룹이 그리는 삼각형 32개까지가 쓰는 서로 다른 정점을 스레드마다 하나씩 나눠 준다(Docs/Design/Polyte 13.4.2절, UE
// NaniteRasterizationCommon.ush DeduplicateVertIndexes). 삼각형 묶음(13.4.1절)은 정점이 32개를 넘지 않는다.
//
// UE는 가장 작은 정점 번호부터 64개만 본다. Rocks의 cluster는 묶음 안의 번호가 더 멀 수 있어 번호 전부(256개)를 본다.
//
// 그룹은 32개 스레드이고 웨이브 크기도 32다(Common/WorkDistribution.rsh와 같다). 스레드의 번호는 WaveGetLaneIndex()다.
#pragma once

#include "/Engine/Shared/PolyteLayout.h"

struct PolyteVertexReuse {
    // 서로 다른 정점의 수와, 이 스레드가 읽을 정점이다. 스레드의 번호가 수보다 작을 때만 뜻이 있다.
    uint vertexCount;
    uint vertexIndex;
    // 이 스레드의 삼각형의 꼭짓점을 맡은 스레드 셋이다.
    uint3 cornerLanes;
};

// mask에서 index번째(0부터)로 낮은 1의 자리다.
uint PolyteSetBitAt(uint mask, uint index) {
    uint place = 0u;
    [unroll]
    for (uint width = 16u; width != 0u; width >>= 1u) {
        const uint low = countbits(mask & ((1u << width) - 1u));
        if (index >= low) {
            index -= low;
            mask >>= width;
            place += width;
        }
    }

    return place;
}

// corners는 이 스레드의 삼각형의 정점 번호다. hasTriangle이 거짓이면 쓰지 않는다. 그룹의 모든 스레드가 함께 부른다.
PolyteVertexReuse ReusePolyteVertices(uint3 corners, bool hasTriangle) {
    static const uint maskWords = PolyteLayoutMaxVertices / 32u;
    const uint lane = WaveGetLaneIndex();
    PolyteVertexReuse reuse;
    reuse.vertexCount = 0u;
    reuse.vertexIndex = 0u;
    reuse.cornerLanes = uint3(0u, 0u, 0u);
    [unroll]
    for (uint word = 0u; word < maskWords; ++word) {
        uint3 bits = uint3(0u, 0u, 0u);
        if (hasTriangle) {
            bits = select(corners / 32u == word, 1u << (corners % 32u), uint3(0u, 0u, 0u));
        }

        const uint mask = WaveActiveBitOr(bits.x | bits.y | bits.z);
        const uint count = countbits(mask);
        // 부호 없는 뺄셈이라 앞의 word에 든 것도 count보다 커진다.
        const uint local = lane - reuse.vertexCount;
        if (local < count) {
            reuse.vertexIndex = word * 32u + PolyteSetBitAt(mask, local);
        }

        reuse.cornerLanes = select(
            bits != 0u,
            reuse.vertexCount + uint3(countbits(mask & (bits.x - 1u)), countbits(mask & (bits.y - 1u)),
                                      countbits(mask & (bits.z - 1u))),
            reuse.cornerLanes);
        reuse.vertexCount += count;
    }

    return reuse;
}
