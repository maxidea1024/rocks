#pragma once

#include "BakeMaterialStageState.h"

// 평가기 준비 인자다(Docs/Design/Ignis 14.9.2절 IG4a2b "Prepare 인자"). 정점 루트와 Normal 결과는
// 평가기가 모듈 결과에서 찾으므로 여기 없다.
//
// 사용 예:
//   BakeMaterialEvaluatorOptions options;
//   options.signedNormal = traits.tangentSpaceNormal || decal;   // decal: DeferredDecal 도메인
//   evaluator.Prepare(module, roots, options);
namespace rocks::bake_material {

struct BakeMaterialEvaluatorOptions {
    // 대표 노멀에 TwoSidedSign을 곱한다(원문 EvaluateMaterialNormal — 번역 traits
    // tangentSpaceNormal이 참이거나 도메인이 DeferredDecal일 때,
    // MaterialSourceWriter.cpp:2610–2629).
    bool signedNormal = false;
    // 픽셀 단계 TexCoord의 출처다(표면 데이터 생성은 늘 Interpolated — Supply는 IG4a2c 하네스 몫).
    BakeMaterialTexCoordSource pixelTexCoordSource = BakeMaterialTexCoordSource::Interpolated;
};

} // namespace rocks::bake_material
