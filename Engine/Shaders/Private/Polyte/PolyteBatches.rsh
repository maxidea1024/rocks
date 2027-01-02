// page에 적힌 삼각형 묶음을 읽는다(Docs/Design/Polyte 13.4.1절, UE NaniteDataDecode.ush의 VertReuseBatchInfo). 묶음 하나는
// 삼각형과 서로 다른 정점이 각각 32개까지라 그룹의 thread가 하나씩 맡는다. C++는 PolytePageView::Batch다.
//
// 사용 예(섹션 구간의 차례로 모든 묶음을 본다):
//   PolyteBatchReader batches = OpenPolyteBatches(polytePages, place, cluster);
//   for (uint range = 0u; range < batches.rangeCount; ++range) {
//       const uint count = LoadPolyteBatchCount(polytePages, batches, range);
//       for (uint index = 0u; index < count; ++index) {
//           const uint2 batch = NextPolyteBatch(polytePages, batches);   // 첫 삼각형, 삼각형의 수
//       }
//   }
#pragma once

#include "/Engine/Private/Polyte/PolytePage.rsh"

struct PolyteBatchReader {
    // 묶음의 수가 시작하는 byte 자리다.
    uint address;
    uint rangeCount;
    // 다음 묶음의 삼각형 수가 있는 bit 자리와 그 첫 삼각형이다.
    uint bit;
    uint firstTriangle;
};

// address부터 bit번째 뒤의 count bit다(8 이하).
uint LoadPolyteBatchBits(ByteAddressBuffer pages, uint address, uint bit, uint count) {
    const uint word = bit / 32u;
    const uint shift = bit % 32u;
    // 묶음은 word의 경계에 걸칠 수 있다. 걸치지 않으면 다음 word를 읽지 않는다: 표의 마지막 word일 수 있다.
    const uint low = pages.Load(address + word * 4u) >> shift;
    const uint high = shift + count > 32u ? pages.Load(address + (word + 1u) * 4u) << (32u - shift) : 0u;
    return (low | high) & PolyteBitMask(count);
}

// 첫 묶음 앞에 선다. place는 목록 항목의 cluster 자리다. voxel cluster에는 쓰지 않는다.
PolyteBatchReader OpenPolyteBatches(ByteAddressBuffer pages, uint place, PolyteCluster cluster) {
    const uint header = PolyteClusterAddress(place) + PolyteClusterBatchWord * 4u;
    PolyteBatchReader reader;
    reader.rangeCount = PolyteSectionRangeCount(cluster);
    reader.address = header;
    if (reader.rangeCount > PolyteInlineSections) {
        reader.address = cluster.page + (pages.Load(header) & PolyteOffsetMask) * 4u;
    }

    reader.bit = max(reader.rangeCount, PolyteInlineSections) * PolyteBatchCountBits;
    reader.firstTriangle = 0u;
    return reader;
}

// 섹션 구간 range의 묶음의 수다.
uint LoadPolyteBatchCount(ByteAddressBuffer pages, PolyteBatchReader reader, uint range) {
    return LoadPolyteBatchBits(pages, reader.address, range * PolyteBatchCountBits, PolyteBatchCountBits);
}

// 다음 묶음의 (첫 삼각형, 삼각형의 수)다.
uint2 NextPolyteBatch(ByteAddressBuffer pages, inout PolyteBatchReader reader) {
    const uint2 batch =
        uint2(reader.firstTriangle,
              LoadPolyteBatchBits(pages, reader.address, reader.bit, PolyteBatchTriangleBits) + 1u);
    reader.bit += PolyteBatchTriangleBits;
    reader.firstTriangle += batch.y;
    return batch;
}
