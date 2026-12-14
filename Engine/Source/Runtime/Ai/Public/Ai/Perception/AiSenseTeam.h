#pragma once

#include <Ai/Perception/AiSense.h>
#include <Ai/Perception/AiTeamStimulusEvent.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks {

// team 감각이다(UE UAISense_Team — Docs/Design/AiRuntime 9.13절). 사건마다 같은 team이고
// broadcaster 위치에서 범위 안인 listener에 적 자극(나이 = informationAge)을 넘긴다.
//
// 사용 예:
//   AiSenseTeam::ReportTeamEvent(world,
//       AiTeamStimulusEvent::Make(world, self, enemy, enemyLocation, 2000.0f));
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSenseTeam final : public AiSense {
public:
    static constexpr StringView SenseTypeName = "Team";

    AiSenseTeam(AiPerceptionSystem& system, AiSenseId id) noexcept;

    // 오류: 할당 실패(Error 로그).
    void RegisterEvent(const AiTeamStimulusEvent& event) noexcept;

    // world의 team 감각에 보고한다(UE OnEvent). 시스템·감각이 없으면 아무것도 하지 않는다.
    static void ReportTeamEvent(World& world, const AiTeamStimulusEvent& event) noexcept;

protected:
    float Update() noexcept override;

private:
    Array<AiTeamStimulusEvent> events_;
};

} // namespace rocks
