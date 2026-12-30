// light grid에서 화면의 자리가 읽을 local 광원의 목록을 찾는다(Docs/Design/Renderer 24.4절). include하기 전에 grid
// 버퍼의 이름을 DIRECT_LIGHTING_LIGHT_GRID로 정해야 한다.
//
// 사용 예:
//   const ForwardLightCell cell = LoadForwardLightCell(ForwardLightGridCell(svPosition, viewDepth));
//   [loop] for (uint entry = 0u; entry < cell.count; ++entry) {
//       const uint lightIndex = forwardLightCounts.x + ForwardLightCellEntry(cell, entry);
//       ...
//   }
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

// light grid 셀 머리 uint 수와 넘침 bit다(LightGrid.h와 같다).
static const uint ForwardLightGridHeaderUints = 2u;
static const uint ForwardLightGridOverflowBit = 0x80000000u;

// 셀 하나의 local 광원 목록이다. 목록이 넘친 셀은 보이는 local 광원 전체를 읽는다.
struct ForwardLightCell {
    uint count;
    uint listBase;
    bool overflow;
};

// 픽셀의 light grid 셀 번호다(UE ComputeLightGridCellIndex — 셀 좌표는 pixel size 나눗셈).
uint ForwardLightGridCell(float4 svPosition, float viewDepth) {
    const uint pixelSize = forwardLightCounts.z;
    const uint2 pixel = uint2(max(svPosition.xy - viewRectMin, float2(0.0, 0.0)));
    const uint x = min(pixel.x / pixelSize, lightGridSize.x - 1u);
    const uint y = min(pixel.y / pixelSize, lightGridSize.y - 1u);
    // near + 9.5 cm보다 가까우면 log2 인자가 0 이하다 — 0단으로 막는다(NaN의 max·uint 변환은 SPIR-V·GLSL에서
    // 정의되지 않는다, CPU LightGridSliceFromDepth와 같다).
    const float argument = viewDepth * lightGridZParams.x + lightGridZParams.y;
    const float sliceValue = argument > 0.0 ? log2(argument) * lightGridZParams.z : 0.0;
    const uint slice = min((uint)max(sliceValue, 0.0), lightGridSize.z - 1u);
    return (slice * lightGridSize.y + y) * lightGridSize.x + x;
}

// local 광원이 하나도 없는 view에서는 부르지 않는다(grid에 셀이 없다).
ForwardLightCell LoadForwardLightCell(uint cell) {
    const uint start = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints];
    const uint packed = DIRECT_LIGHTING_LIGHT_GRID[cell * ForwardLightGridHeaderUints + 1u];
    // 목록은 머리 전체 뒤다(반사 capture가 있으면 머리가 두 벌 — Renderer 30.3절 RS7b3).
    const uint cellCount = lightGridSize.x * lightGridSize.y * lightGridSize.z;
    const uint headerCells = cellCount * (reflectionCaptureParameters.y > 0u ? 2u : 1u);
    ForwardLightCell result;
    result.overflow = (packed & ForwardLightGridOverflowBit) != 0u;
    result.count = result.overflow ? forwardLightCounts.y : packed;
    result.listBase = headerCells * ForwardLightGridHeaderUints + start;
    return result;
}

// 목록의 entry째 local 광원의 번호다. 광원 데이터의 자리는 여기에 directional의 수를 더한다.
uint ForwardLightCellEntry(ForwardLightCell cell, uint entry) {
    return cell.overflow ? entry : DIRECT_LIGHTING_LIGHT_GRID[cell.listBase + entry];
}
