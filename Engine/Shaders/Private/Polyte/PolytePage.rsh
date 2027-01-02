// Polyte page에서 cluster 하나를 읽는다(Docs/Design/Polyte 3.2절, 배치는 Shared/PolyteLayout.h). C++의
// PolyteData/PolytePageView.h와 같은 값을 낸다.
//
// 사용 예:
//   const PolyteCluster cluster = LoadPolyteCluster(polytePages, place);
//   const uint3 corners = LoadPolyteTriangle(polytePages, cluster, triangleIndex);
//   const float3 local = LoadPolytePosition(polytePages, cluster, corners.x);
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/PolyteLayout.h"

struct PolyteCluster {
    // page의 첫 byte다.
    uint page;
    uint vertexCount;
    uint triangleCount;
    // voxel cluster의 brick 수다. 0이면 삼각형 cluster다. voxel cluster는 정점 하나가 voxel 하나이고 삼각형이 없다
    // (10.4절). brick은 PolyteVoxel.rsh로 읽는다.
    uint brickCount;
    // page 처음부터 센 word 자리다. voxel cluster면 brick 자료의 자리다.
    uint positionPlace;
    uint trianglePlace;
    int3 positionMin;
    uint3 positionBits;
    // 격자 한 칸의 크기(cm)다.
    float spacing;
    // 섹션 구간의 두 word다.
    uint2 sections;
    // 스킨 자료의 자리(page 처음부터 센 word), 정점마다의 영향 수(0이면 스킨 자료가 없다), 본 번호와 가중치의 bit 수,
    // cluster가 쓰는 본의 수(0이면 너무 많다)다(8.3절).
    uint skinPlace;
    uint influences;
    uint boneIndexBits;
    uint boneWeightBits;
    uint boneCount;
};

// 낮은 count bit만 선 값이다(count < 32).
uint PolyteBitMask(uint count) {
    return (1u << count) - 1u;
}

// value의 낮은 count bit(21 이하)를 꺼낸다.
uint TakePolyteBits(inout uint2 value, uint count) {
    const uint result = value.x & PolyteBitMask(count);
    if (count != 0u) {
        value.x = (value.x >> count) | (value.y << (32u - count));
        value.y >>= count;
    }

    return result;
}

// byte 자리 start의 word부터 bit번째 뒤의 64 bit를 읽는다. words는 그 자리부터의 word 셋이다.
uint2 AlignPolyteBits(uint3 words, uint shift) {
    uint2 value = words.xy;
    if (shift != 0u) {
        value = uint2((words.x >> shift) | (words.y << (32u - shift)), (words.y >> shift) | (words.z << (32u - shift)));
    }

    return value;
}

// 목록 항목의 cluster 자리(자리 번호 << 12 | page 안 번호)가 가리키는 page의 첫 byte다.
uint PolytePageAddress(uint place) {
    return (place >> PolytePlaceUnitShift) * PolyteRootPageWords * 4u;
}

// 그 cluster의 머리의 첫 byte다.
uint PolyteClusterAddress(uint place) {
    return PolytePageAddress(place) +
           (PolytePageHeaderWords + (place & PolytePlaceClusterBits) * PolyteClusterWords) * 4u;
}

// place는 목록 항목의 cluster 자리다.
PolyteCluster LoadPolyteCluster(ByteAddressBuffer pages, uint place) {
    const uint page = PolytePageAddress(place);
    const uint header = PolyteClusterAddress(place);
    const uint4 counts = pages.Load4(header + PolyteClusterVertexWord * 4u);
    const uint4 grid = pages.Load4(header + PolyteClusterPositionMin * 4u);
    const uint precision = grid.w;
    PolyteCluster cluster;
    cluster.page = page;
    const bool voxels = (counts.x & PolyteVoxels) != 0u;
    const uint items = ((counts.y >> PolyteTriangleCountShift) & PolyteTriangleCountMask) + 1u;
    cluster.vertexCount = voxels ? counts.y & PolyteOffsetMask
                                 : ((counts.x >> PolyteVertexCountShift) & PolyteVertexCountMask) + 1u;
    cluster.triangleCount = voxels ? 0u : items;
    cluster.brickCount = voxels ? items : 0u;
    cluster.positionPlace = counts.x & PolyteOffsetMask;
    cluster.trianglePlace = voxels ? 0u : counts.y & PolyteOffsetMask;
    cluster.positionMin = int3(grid.xyz);
    cluster.positionBits =
        uint3(precision, precision >> PolytePositionBitsShift, precision >> (PolytePositionBitsShift * 2u)) &
        PolytePositionBitsMask;
    // 2^-정밀도다. 머리에 드는 정밀도(−20–43)에서 늘 정규 실수다.
    cluster.spacing =
        asfloat((127u + PolytePrecisionBias - ((precision >> PolytePrecisionShift) & PolytePrecisionMask)) << 23u);
    cluster.sections = pages.Load2(header + PolyteClusterSectionWord * 4u);
    cluster.skinPlace = (counts.w >> PolyteSkinPlaceShift) & PolyteOffsetMask;
    cluster.influences = (counts.w >> PolyteInfluenceCountShift) & PolyteInfluenceCountMask;
    cluster.boneIndexBits = (counts.w >> PolyteBoneIndexBitsShift) & PolyteBoneBitsMask;
    cluster.boneWeightBits = (counts.w >> PolyteBoneWeightBitsShift) & PolyteBoneBitsMask;
    cluster.boneCount = counts.y >> PolyteBoneCountShift;
    return cluster;
}

// 삼각형의 정점 번호 셋이다. 도는 방향은 원래와 같다.
uint3 LoadPolyteTriangle(ByteAddressBuffer pages, PolyteCluster cluster, uint triangleIndex) {
    const uint bit = triangleIndex * PolyteTriangleBits;
    const uint2 words = pages.Load2(cluster.page + (cluster.trianglePlace + bit / 32u) * 4u);
    const uint code = AlignPolyteBits(uint3(words, 0u), bit % 32u).x & PolyteBitMask(PolyteTriangleBits);
    const uint first = code & PolyteBitMask(PolyteTriangleBaseBits);
    return uint3(first, first + ((code >> PolyteTriangleBaseBits) & PolyteBitMask(PolyteTriangleDeltaBits)),
                 first + (code >> (PolyteTriangleBaseBits + PolyteTriangleDeltaBits)));
}

// 정점의 local 위치(cm)다.
float3 LoadPolytePosition(ByteAddressBuffer pages, PolyteCluster cluster, uint vertexIndex) {
    const uint3 bits = cluster.positionBits;
    const uint bit = vertexIndex * (bits.x + bits.y + bits.z);
    const uint3 words = pages.Load3(cluster.page + (cluster.positionPlace + bit / 32u) * 4u);
    uint2 value = AlignPolyteBits(words, bit % 32u);
    const uint x = TakePolyteBits(value, bits.x);
    const uint y = TakePolyteBits(value, bits.y);
    const uint z = TakePolyteBits(value, bits.z);
    precise const float3 position = float3(cluster.positionMin + int3(x, y, z)) * cluster.spacing;
    return position;
}

// 삼각형(voxel cluster는 brick)이 든 섹션 번호다.
uint LoadPolyteSection(ByteAddressBuffer pages, PolyteCluster cluster, uint triangleIndex) {
    uint section = 0u;
    if ((cluster.sections.x & PolyteSectionTable) != 0u) {
        const uint table = cluster.page + (cluster.sections.x & PolyteOffsetMask) * 4u;
        const uint count = (cluster.sections.x >> PolyteSectionCountShift) & PolyteSectionCountMask;
        // 구간은 첫 삼각형의 차례다. 시작이 이 삼각형 뒤가 아닌 마지막 구간을 찾는다.
        [loop]
        for (uint index = 0u; index < count; ++index) {
            const uint entry = pages.Load(table + index * 4u);
            if (((entry >> PolyteSectionFirstShift) & PolyteSectionTriangleMask) > triangleIndex) {
                break;
            }

            section = entry & PolyteSectionNumberMask;
        }
    } else {
        const uint first = cluster.sections.y & PolyteInlineLengthMask;
        const uint second = (cluster.sections.y >> PolyteInlineLengthShift) & PolyteInlineLengthMask;
        const uint range = triangleIndex < first ? 0u : triangleIndex < first + second ? 1u : 2u;
        section = (cluster.sections.x >> (range * PolyteInlineSectionShift)) & PolyteInlineSectionMask;
    }

    return section;
}

// cluster 안에서 같은 섹션이 이어지는 구간의 수다(1 이상).
uint PolyteSectionRangeCount(PolyteCluster cluster) {
    const uint first = cluster.sections.y & PolyteInlineLengthMask;
    const uint second = (cluster.sections.y >> PolyteInlineLengthShift) & PolyteInlineLengthMask;
    const uint inlineCount = first + second < cluster.triangleCount + cluster.brickCount ? 3u : second != 0u ? 2u : 1u;
    return (cluster.sections.x & PolyteSectionTable) != 0u
               ? (cluster.sections.x >> PolyteSectionCountShift) & PolyteSectionCountMask
               : inlineCount;
}

// 구간 range(PolyteSectionRangeCount 미만)의 섹션 번호다. 같은 섹션이 두 구간에 나올 수 있다.
uint LoadPolyteRangeSection(ByteAddressBuffer pages, PolyteCluster cluster, uint range) {
    uint section = (cluster.sections.x >> (range * PolyteInlineSectionShift)) & PolyteInlineSectionMask;
    if ((cluster.sections.x & PolyteSectionTable) != 0u) {
        const uint table = cluster.page + (cluster.sections.x & PolyteOffsetMask) * 4u;
        section = pages.Load(table + range * 4u) & PolyteSectionNumberMask;
    }

    return section;
}
