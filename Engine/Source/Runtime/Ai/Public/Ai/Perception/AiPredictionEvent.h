#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 위치 예측 요청이다(UE FAIPredictionEvent — Docs/Design/AiRuntime 9.13절): requestor(perception
// listener)가 predictedActor의 timeToPredict초 뒤 위치를 받는다.
struct AiPredictionEvent {
    ObjectHandle requestor;
    ObjectHandle predictedActor;
    float timeToPredict = 0.0f;
};

} // namespace rocks
