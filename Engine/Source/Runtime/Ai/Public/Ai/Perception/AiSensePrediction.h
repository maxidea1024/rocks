#pragma once

#include <Ai/Perception/AiPredictionEvent.h>
#include <Ai/Perception/AiSense.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks {

// prediction 감각이다(UE UAISense_Prediction — Docs/Design/AiRuntime 9.13절). 요청마다 requestor
// (IAiPerceptionListener)의 perception component에 예측 위치(지금 위치 + 속도 × 시간) 자극을
// 넘긴다.
//
// 사용 예:
//   AiSensePrediction::RequestControllerPredictionEvent(world, ai, enemy, 0.5f);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSensePrediction final : public AiSense {
public:
    static constexpr StringView SenseTypeName = "Prediction";

    AiSensePrediction(AiPerceptionSystem& system, AiSenseId id) noexcept;

    // 오류: 할당 실패(Error 로그).
    void RegisterEvent(const AiPredictionEvent& event) noexcept;

    // controller(IAiPerceptionListener)가 요청한다(UE RequestControllerPredictionEvent).
    // 시스템·감각이 없으면 아무것도 하지 않는다.
    static void RequestControllerPredictionEvent(World& world, ObjectHandle controller,
                                                 ObjectHandle predictedActor,
                                                 float predictionTime) noexcept;
    // pawn의 Controller가 있으면 그 이름으로 요청한다(UE RequestPawnPredictionEvent).
    static void RequestPawnPredictionEvent(World& world, ObjectHandle pawn,
                                           ObjectHandle predictedActor,
                                           float predictionTime) noexcept;

protected:
    float Update() noexcept override;

private:
    Array<AiPredictionEvent> events_;
};

} // namespace rocks
