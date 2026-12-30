#pragma once

#include <Base/Types.h>
#include <Plume/PlumeRibbonTessellationMode.h>

namespace rocks {

// Ribbon 렌더러 하나의 나눔 설정이다(UE FNiagaraRibbonTessellationConfig — Docs/Design/Plume/
// 10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.4절). 나눔 수 식은 렌더러(FU13b)가 view마다
// 계산하고, 이 값과 평활 상태(PlumeRibbonTessellationSmoothing)를 받는다(대응은 10.15.9절).
// - minAngleRadians: 자산 tessellationAngle(도)을 (0, 1)이면 1로 올린 뒤 라디안으로 바꾼 값.
//
// 사용 예:
//   const PlumeRibbonTessellationSettings settings = PlumeMakeRibbonTessellationSettings(ribbon);
//
// 수명: 값 타입이다.
struct PlumeRibbonTessellationSettings {
    PlumeRibbonTessellationMode mode = PlumeRibbonTessellationMode::Automatic;
    int32 customFactor = 0;
    bool useConstantFactor = false;
    float minAngleRadians = 0.0f;
    bool screenSpace = false;
};

} // namespace rocks
