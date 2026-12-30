// 전역 거리장을 만드는 CS들이 함께 쓰는 좌표와 배치다(Docs/Design/Renderer 37.5c절 3.3 — UE
// GlobalDistanceFieldUpdate.ush). pass는 clipmap 하나의 층 하나를 갱신한다.
//
// include하기 전에 root 상수 GlobalDistanceFieldUpdateRoot(C++ GlobalDistanceFieldUpdateConstants)를 선언해야 한다:
//   clipmapCenterHigh: 중심의 상위 xyz, 반 크기(cm)
//   clipmapCenterLow: 중심의 하위 xyz, 넣는 객체의 최소 반지름(cm)
//   clipmapScroll: page 표를 감싸 읽는 시작 xyz, 축마다 page 수
//   pageTables: 이 층·움직이지 않는 층·읽는 표의 시작(word), 층(GlobalDistanceFieldLayer*)
//   counts: 객체 수, 갱신 상자 수, 칸 객체 목록의 크기, atlas의 page 수
//   terrains: 이 pass가 보는 지형의 수와 목록에서의 시작, 지형이 가까운 page를 표시했으면 1, 0
//
// 위치는 clipmap 중심에 상대적인 world(cm)다.
#pragma once

#include "/Engine/Shared/GlobalDistanceFieldLayout.h"

float GlobalFieldExtent() {
    return GlobalDistanceFieldUpdateRoot.clipmapCenterHigh.w;
}

uint GlobalFieldPagesPerAxis() {
    return GlobalDistanceFieldUpdateRoot.clipmapScroll.w;
}

uint GlobalFieldCellsPerAxis() {
    return GlobalFieldPagesPerAxis() / GlobalDistanceFieldCellPages;
}

float GlobalFieldPageLength() {
    return 2.0 * GlobalFieldExtent() / float(GlobalFieldPagesPerAxis());
}

float GlobalFieldVoxelLength() {
    return GlobalFieldPageLength() / float(GlobalDistanceFieldUniquePageSize);
}

float GlobalFieldInfluenceRadius() {
    return GlobalFieldVoxelLength() * float(GlobalDistanceFieldInfluenceVoxels);
}

// page의 가장 작은 모서리다(voxel 0의 위치).
float3 GlobalFieldPageCorner(uint3 page) {
    return float3(page) * GlobalFieldPageLength() - GlobalFieldExtent();
}

// page가 표에서 놓이는 자리다(층의 시작을 뺀 번호).
uint GlobalFieldPageSlot(uint3 page) {
    const uint pages = GlobalFieldPagesPerAxis();
    const uint3 wrapped = (page + GlobalDistanceFieldUpdateRoot.clipmapScroll.xyz) % pages;
    return (wrapped.z * pages + wrapped.y) * pages + wrapped.x;
}

uint PackGlobalFieldCoord(uint3 value) {
    return value.x | (value.y << 8u) | (value.z << 16u);
}

uint3 UnpackGlobalFieldCoord(uint packed) {
    return uint3(packed & 0xFFu, (packed >> 8u) & 0xFFu, (packed >> 16u) & 0xFFu);
}

// 두 float로 나눈 world 위치의 상대 위치다. 상위끼리 먼저 빼는 순서를 precise로 지킨다.
float3 GlobalFieldRelativePosition(float3 worldHigh, float3 worldLow) {
    precise const float3 relative = (worldHigh - GlobalDistanceFieldUpdateRoot.clipmapCenterHigh.xyz) +
                                    (worldLow - GlobalDistanceFieldUpdateRoot.clipmapCenterLow.xyz);
    return relative;
}

// 두 상자 사이 거리의 제곱이다(겹치면 0).
float GlobalFieldBoxDistanceSquared(float3 centerA, float3 extentA, float3 centerB, float3 extentB) {
    const float3 gap = max(abs(centerA - centerB) - (extentA + extentB), 0.0);
    return dot(gap, gap);
}

// ---- 칸 객체 목록 버퍼: 쓴 수(word 0), 칸마다 (수, 시작) 두 word, 객체 번호들 ----
uint GlobalFieldCellHeaderAddress(uint3 cell) {
    const uint cells = GlobalFieldCellsPerAxis();
    return 4u + ((cell.z * cells + cell.y) * cells + cell.x) * 8u;
}

uint GlobalFieldCellObjectAddress(uint index) {
    const uint cells = GlobalFieldCellsPerAxis();
    return 4u + cells * cells * cells * 8u + index * 4u;
}

// page의 객체 격자에서 칸(번호는 X가 가장 빠르다)이 놓이는 주소다.
uint GlobalFieldObjectCellAddress(uint number, uint cell) {
    return (number * GlobalDistanceFieldObjectCells + cell) * GlobalDistanceFieldObjectCellBytes;
}

// atlas에서 page가 놓이는 자리(page 단위)다.
uint3 GlobalFieldAtlasPage(uint number) {
    return uint3(number % GlobalDistanceFieldAtlasPagesPerAxis,
                 number / GlobalDistanceFieldAtlasPagesPerAxis % GlobalDistanceFieldAtlasPagesPerAxis,
                 number / (GlobalDistanceFieldAtlasPagesPerAxis * GlobalDistanceFieldAtlasPagesPerAxis));
}
