// 피사계 심도(DOF)의 밝은 점 흩뿌리기(hybrid scatter) 셰이더들이 같이 쓰는 목록 배치다(Docs/Design/Renderer 51.5.8절
// PP2c, UE DOFHybridScatterCommon.ush). C++ 짝은 Renderer/PostDepthOfFieldScatter.h다.
//
// 목록 버퍼(float4 단위):
//   0: (전경 묶음 수, 배경 묶음 수, 0, 0) — uint
//   묶음(2 × 2 픽셀)마다 다섯: (첫 픽셀 가운데 xy, 0, 0), 픽셀 넷의 (흩뿌릴 색, gather 픽셀 기준 CoC 반경의 절댓값)
#pragma once

static const uint DepthOfFieldScatterHeader = 1u;
static const uint DepthOfFieldScatterGroupStride = 5u;
static const uint DepthOfFieldScatterPixels = 4u;
// 그리기 instance 하나가 그리는 묶음 수와 묶음마다 index 수다.
static const uint DepthOfFieldScatterGroupsPerInstance = 16u;
static const uint DepthOfFieldScatterGroupIndices = 6u;
static const uint DepthOfFieldScatterElementBytes = 16u;

// 층의 첫 묶음 번호가 base일 때 slot번째 묶음의 첫 원소다.
uint DepthOfFieldScatterElement(uint base, uint slot) {
    return DepthOfFieldScatterHeader + (base + slot) * DepthOfFieldScatterGroupStride;
}
