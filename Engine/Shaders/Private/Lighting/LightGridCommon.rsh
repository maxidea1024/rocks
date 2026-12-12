// light grid 셀 판정 공용이다(Docs/Design/Renderer 24.4절 RS1c2 — UE LightGridInjection.usf ComputeCellBounds·
// OverlapsLight·IsAabbOutsideInfiniteAcuteConeApprox와 같은 식, CPU 참조 Renderer/LightGrid.cpp와 같은 판정).
// 개수·쓰기 CS가 include한다(상수 LightGrid, 판정 데이터 LightGridCulling).
#pragma once

#include "/Engine/Generated/RendererShaders/LightGridConstants.rsh"

// local 광원마다 float4 둘: (view 위치, 반경), (원뿔 축 = 비추는 방향, tan(outer) 또는 0).
Buffer<float4> LightGridCulling;

// 원뿔 축과 셀 중심이 거의 평행인지 보는 상대 하한이다(분리 평면이 없다 — 겹친다고 본다).
static const float LightGridAxisEpsilon = 1e-12;
// 판정 데이터 w의 rect light 표지다(Renderer/LightGrid.h LightGridRectLightMarker).
static const float LightGridRectLightMarker = -1.0;

struct LightGridCellBounds {
    float3 center;
    float3 extent;
};

// 선형 셀 번호의 (x, y, z)다(UE ComputeLightGridCellIndex의 역).
uint3 LightGridCellCoordinate(uint cell) {
    const uint sizeX = LightGrid.gridSize.x;
    const uint sizeY = LightGrid.gridSize.y;
    return uint3(cell % sizeX, (cell / sizeX) % sizeY, cell / (sizeX * sizeY));
}

// 단 slice의 가까운 깊이(cm)다(UE ComputeCellNearViewDepthFromZSlice — 0단 near, sizeZ단은 마지막 단 깊이).
float LightGridSliceDepth(uint slice) {
    if (slice == 0u) {
        return LightGrid.zParams.w;
    }

    if (slice == LightGrid.gridSize.z) {
        return LightGrid.tile.z;
    }

    return (exp2((float)slice / LightGrid.zParams.z) - LightGrid.zParams.y) / LightGrid.zParams.x;
}

// 깊이 depth에서 ndc의 view xy다(축마다 ndc·(z·a + b) + (z·c + d) — off-center·jitter·직교 이동 포함).
float2 LightGridNdcToView(float2 ndc, float depth) {
    const float2 a = float2(LightGrid.projectionX.x, LightGrid.projectionY.x);
    const float2 b = float2(LightGrid.projectionX.y, LightGrid.projectionY.y);
    const float2 c = float2(LightGrid.projectionX.z, LightGrid.projectionY.z);
    const float2 d = float2(LightGrid.projectionX.w, LightGrid.projectionY.w);
    return ndc * (depth * a + b) + (depth * c + d);
}

// 머리 수다(반사 capture가 있으면 셀 × 2 — Renderer 30.3절 RS7b3).
uint LightGridVirtualCellCount() {
    return LightGrid.counts.z * (LightGrid.counts.w > 0u ? 2u : 1u);
}

// 가상 셀 c가 덮는 항목 범위(culling 항목 번호 [first, first + count))다: c < 셀 수면 local 광원, 그
// 밖은 반사 capture(local 뒤)다.
void LightGridVirtualCellEntries(uint virtualCell, out uint first, out uint count) {
    const bool captures = virtualCell >= LightGrid.counts.z;
    first = captures ? LightGrid.counts.x : 0u;
    count = captures ? LightGrid.counts.w : LightGrid.counts.x;
}

// 셀 view 공간 bounds다: 타일 ndc 네 모서리 × 가까운·먼 깊이의 view xy 범위, z는 단 깊이.
LightGridCellBounds LightGridComputeCellBounds(uint3 coordinate) {
    const float2 tileMin = float2(coordinate.xy) * LightGrid.tile.xy + float2(-1.0, 1.0);
    const float2 tileMax = float2(coordinate.xy + 1u) * LightGrid.tile.xy + float2(-1.0, 1.0);
    const float nearDepth = LightGridSliceDepth(coordinate.z);
    const float farDepth = LightGridSliceDepth(coordinate.z + 1u);
    const float2 a = LightGridNdcToView(tileMin, nearDepth);
    const float2 b = LightGridNdcToView(tileMax, nearDepth);
    const float2 c = LightGridNdcToView(tileMin, farDepth);
    const float2 d = LightGridNdcToView(tileMax, farDepth);
    const float2 low = min(min(a, b), min(c, d));
    const float2 high = max(max(a, b), max(c, d));
    LightGridCellBounds bounds;
    bounds.center = float3(0.5 * (low + high), 0.5 * (nearDepth + farDepth));
    bounds.extent = float3(high - bounds.center.xy, farDepth - bounds.center.z);
    return bounds;
}

// 셀과 local 광원 light가 겹치는가다(구 vs AABB 거리² < R², spot은 원뿔 분리 평면 근사).
bool LightGridOverlapsLight(LightGridCellBounds cell, uint light) {
    const float4 positionAndRadius = LightGridCulling[light * 2u];
    const float4 axisAndTan = LightGridCulling[light * 2u + 1u];
    const float3 outside = max(abs(positionAndRadius.xyz - cell.center) - cell.extent, 0.0);
    if (!(dot(outside, outside) < positionAndRadius.w * positionAndRadius.w)) {
        return false;
    }

    // rect(32.14절 RS9e2b — UE IsAabbInFrontOfPlane): 셀 전체가 광원 면 뒤(비추는 방향 반대쪽)면 겹치지 않는다.
    if (axisAndTan.w == LightGridRectLightMarker) {
        const float3 d = cell.center - positionAndRadius.xyz;
        return !(-dot(d, axisAndTan.xyz) > dot(cell.extent, abs(axisAndTan.xyz)));
    }

    if (!(axisAndTan.w > 0.0)) {
        return true;
    }

    const float3 d = cell.center - positionAndRadius.xyz;
    const float3 side = cross(cross(d, axisAndTan.xyz), axisAndTan.xyz);
    // 셀 중심이 축 위면 분리 평면이 없다 — 겹친다고 본다(NaN 비교에 기대지 않는다).
    if (dot(side, side) <= LightGridAxisEpsilon * max(dot(d, d), 1.0)) {
        return true;
    }

    const float3 normal = -axisAndTan.w * axisAndTan.xyz - normalize(side);
    return !(dot(d, normal) > dot(cell.extent, abs(normal)));
}
