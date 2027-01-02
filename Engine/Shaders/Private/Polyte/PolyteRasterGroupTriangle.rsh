// 그룹의 thread가 나눠 옮긴 정점으로 삼각형을 채우는 CS의 공용 부분이다(Docs/Design/Polyte 5.5.2절). 픽셀을 쓰는 함수는
// PolyteRasterTriangle.rsh와 같다.
//
// 사용 예:
//   PolyteGroupPoints[vertex_] = int2(round(pixel * float(PolyteSubpixels)));   // 정점마다
//   PolyteGroupDepths[vertex_] = depth;
//   GroupMemoryBarrierWithGroupSync();
//   PolyteScreenTriangle tri;
//   if (SetupPolyteTriangle(corners, flipped, twoSided, int4(0, 0, size - 1), tri)) {
//       FillPolyteTriangle(tri, word);
//   }
#pragma once

#include "/Engine/Private/Polyte/PolyteRasterTriangle.rsh"

// 1/PolyteSubpixels 픽셀 단위의 자리와 깊이다. 부르는 쪽이 그룹의 thread로 나눠 채우고 barrier를 넣는다.
groupshared int2 PolyteGroupPoints[PolyteLayoutMaxVertices];
groupshared float PolyteGroupDepths[PolyteLayoutMaxVertices];

// corners는 정점의 번호다. 나머지는 SetupPolytePoints와 같다.
bool SetupPolyteTriangle(uint3 corners, bool flipped, bool twoSided, int4 clip, out PolyteScreenTriangle result) {
    const int2 points[3] = { PolyteGroupPoints[corners.x], PolyteGroupPoints[corners.y], PolyteGroupPoints[corners.z] };
    const float3 depths =
        float3(PolyteGroupDepths[corners.x], PolyteGroupDepths[corners.y], PolyteGroupDepths[corners.z]);
    return SetupPolytePoints(points, depths, flipped, twoSided, clip, result);
}
