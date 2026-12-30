#pragma once

// skinning 행렬 하나다(행 벡터 p·M 4×3 affine의 열 셋 — RenderBase 결정 R18, AnimationRuntime
// SkinningMatrix와 같은 배치). 셰이더는 성분 i를 dot(float4(p, 1), columns[i])로 구한다. skin
// pose(RenderSkinPose)와 천 결과의 기준 본 → 컴포넌트 변환(RenderClothData — Docs/Design/Renderer
// 38.5e절 RS12e)이 같이 쓴다.
//
// 스레드: 값 타입이다(동기화 없음).
namespace rocks::render {

struct RenderSkinBone {
    float columns[3][4] = {};
};

} // namespace rocks::render
