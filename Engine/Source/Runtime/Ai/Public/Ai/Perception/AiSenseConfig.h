#pragma once

#include <Ai/Perception/AiStimulus.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks {

class AiPerceptionComponent;
class GameplayDebuggerReport;

// 감각 설정의 공통 부분이다(UE UAISenseConfig — Docs/Design/AiRuntime 9.9절). 감각마다 이 struct를
// 이은 설정 struct(AiSenseConfigHearing 등)가 있고, AiPerceptionComponent가
// InstancedStruct<AiSenseConfig>로 쥔다. 설정 struct 형식이 감각 종류를 정한다(perception 시스템의
// 감각 종류 표). 기반 자체는 감각이 없다.
//
// 사용 예:
//   AiSenseConfigHearing hearing;
//   hearing.hearingRange = 1500.0f;
//   hearing.maxAge = 5.0f;   // 5초 뒤 만료
//   (void)perception.ConfigureSense(hearing);
ROCKS_STRUCT()
struct ROCKS_AI_API AiSenseConfig {
    ROCKS_GENERATED_BODY()

    // 만료 나이다(UE GetMaxAge): maxAge가 0이면 만료 없음(NeverHappenedAge).
    float MaxAge() const noexcept {
        return maxAge == 0.0f ? AiStimulus::NeverHappenedAge : maxAge;
    }

    // 설정을 게임플레이 디버거의 보고서에 쓴다(UE DescribeSelfToGameplayDebugger —
    // Docs/Design/AiRuntime 15.5절). sense는 감각의 이름, perception은 이 설정을 가진 component다.
    // 기본은 이름과 색 한 줄이다. 파생 struct가 같은 이름과 인자로 다시 정하면 그것을 부른다
    // (AiSenseTypeInfo::Of).
    void DescribeTo(StringView sense, const AiPerceptionComponent& perception,
                    GameplayDebuggerReport& out) const noexcept;

    // 디버그 표시 색이다(UE DebugColor — 감각 설정마다 기본이 다르다).
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "Debug draw color of this sense.")
    Color debugColor = Color(255, 255, 255);
    // 이 나이(초)가 지난 자극은 만료다(UE MaxAge — 0이면 만료 없음).
    ROCKS_PROPERTY(Edit, Category = "Sense", Units = "Seconds",
                   Help = "Age in seconds after which a stimulus expires. Zero never expires.")
    float maxAge = 0.0f;
    // 처음부터 켜져 있는지다(UE bStartsEnabled).
    ROCKS_PROPERTY(Edit, Category = "Sense", Help = "The sense starts enabled.")
    bool startsEnabled = true;
};

} // namespace rocks
