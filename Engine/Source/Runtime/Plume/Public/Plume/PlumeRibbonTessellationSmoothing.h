#pragma once

namespace rocks {

// 프레임 사이에 평활한 Ribbon 구간 통계다(UE FNiagaraRibbonTessellationSmoothingData —
// Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.7절). 렌더러 인스턴스가
// 가지고 PlumeUpdateRibbonTessellationSmoothing이 프레임마다 갱신한다. 렌더러(FU13b)의 나눔 수
// 식이 읽는다.
// - angle·curvature: 평균 꺾인 각(라디안)과 곡률 반지름.
// - twistAngle·twistCurvature: 평균 비틀린 각과 비틀림 곡률(UE처럼 평균 폭).
// - totalSegmentLength: 앞 프레임의 구간 길이 합(다음 프레임 혼합 비율).
//
// 사용 예:
//   PlumeRibbonTessellationSmoothing smoothing;
//   PlumeUpdateRibbonTessellationSmoothing(data, config.hasTwist, smoothing);
//
// 수명: 값 타입이다.
struct PlumeRibbonTessellationSmoothing {
    float angle = 0.0f;
    float curvature = 0.0f;
    float twistAngle = 0.0f;
    float twistCurvature = 0.0f;
    float totalSegmentLength = 0.0f;
};

} // namespace rocks
