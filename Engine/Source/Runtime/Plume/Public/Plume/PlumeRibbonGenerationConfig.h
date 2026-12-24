#pragma once

#include <Base/Types.h>
#include <Plume/PlumeRibbonIdKind.h>

namespace rocks {

// Ribbon 정점 자료 만들기 설정이다(UE FNiagaraRibbonGenerationConfig — Docs/Design/Plume/
// 10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.4절). 렌더러 자산과 런타임 layout에서
// PlumeMakeRibbonGenerationConfig로 만든다.
// - curveTension: 자산 값에 0.99 상한을 건 값(UE GetCurveTension).
// - maxNumRibbons: 자산 값 그대로(CPU 생성은 읽지 않음 — PUD224, GPU 초기화 PU9).
// - hasTwist: Twist·Width 열이 둘 다 있음.
// - hasCustomU0·hasCustomU1: 채널의 U 덮어쓰기가 켜지고 열이 있음(U 계산을 건너뜀).
//
// 사용 예:
//   const PlumeRibbonGenerationConfig config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
//   if (config.wantsAutomaticTessellation) { ... }
//
// 수명: 값 타입이다.
struct PlumeRibbonGenerationConfig {
    uint32 materialParamValidMask = 0;
    float curveTension = 0.0f;
    int32 maxNumRibbons = 0;
    PlumeRibbonIdKind ribbonIdKind = PlumeRibbonIdKind::None;
    bool hasTwist = false;
    bool hasCustomU0 = false;
    bool hasCustomU1 = false;
    bool wantsConstantTessellation = false;
    bool wantsAutomaticTessellation = false;
    bool preciseMotionVectors = false;
};

} // namespace rocks
