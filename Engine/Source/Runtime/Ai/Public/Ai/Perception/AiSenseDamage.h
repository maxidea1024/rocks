#pragma once

#include <Ai/Perception/AiDamageEvent.h>
#include <Ai/Perception/AiSense.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks {

// damage 감각이다(UE UAISense_Damage — Docs/Design/AiRuntime 9.13절). 피해 사건마다 맞은 Actor(또는
// 그 Pawn의 Controller)의 perception component에 자극(원천 = instigator)을 넘긴다.
//
// 사용 예:
//   AiSenseDamage::ReportDamageEvent(world, victim, attacker, 10.0f, attackerLocation, hitPoint);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSenseDamage final : public AiSense {
public:
    static constexpr StringView SenseTypeName = "Damage";

    AiSenseDamage(AiPerceptionSystem& system, AiSenseId id) noexcept;

    // damagedActor가 있는 사건만 넣는다(UE RegisterEvent). 오류: 할당 실패(Error 로그).
    void RegisterEvent(const AiDamageEvent& event) noexcept;

    // world의 damage 감각에 보고한다(UE ReportDamageEvent). 시스템·감각이 없으면 아무것도 하지
    // 않는다.
    static void ReportDamageEvent(World& world, ObjectHandle damagedActor, ObjectHandle instigator,
                                  float amount, const Vec3d& location, const Vec3d& hitLocation,
                                  Name tag = Name()) noexcept;

protected:
    float Update() noexcept override;

private:
    Array<AiDamageEvent> events_;
};

} // namespace rocks
