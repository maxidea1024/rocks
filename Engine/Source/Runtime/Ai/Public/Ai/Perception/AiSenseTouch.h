#pragma once

#include <Ai/Perception/AiSense.h>
#include <Ai/Perception/AiTouchEvent.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/StringView.h>

namespace rocks {

// touch 감각이다(UE UAISense_Touch — Docs/Design/AiRuntime 9.13절). 접촉 사건마다 닿은 Actor(또는
// 그 Pawn의 Controller)의 perception component에 소속이 맞으면 자극(원천 = otherActor)을 넘긴다.
//
// 사용 예:
//   AiSenseTouch::ReportTouchEvent(world, guard, intruder, contactPoint);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSenseTouch final : public AiSense {
public:
    static constexpr StringView SenseTypeName = "Touch";

    AiSenseTouch(AiPerceptionSystem& system, AiSenseId id) noexcept;

    // 오류: 할당 실패(Error 로그).
    void RegisterEvent(const AiTouchEvent& event) noexcept;

    // world의 touch 감각에 보고한다(UE ReportTouchEvent — otherActor의 team을 채운다).
    // 시스템·감각이 없으면 아무것도 하지 않는다.
    static void ReportTouchEvent(World& world, ObjectHandle touchReceiver, ObjectHandle otherActor,
                                 const Vec3d& location) noexcept;

    void OnNewListener(const AiPerceptionListener& listener,
                       const AiPerceptionComponent& component) noexcept override;
    void OnListenerUpdate(const AiPerceptionListener& listener,
                          const AiPerceptionComponent& component) noexcept override;
    void OnListenerRemoved(const AiPerceptionListener& listener) noexcept override;

protected:
    float Update() noexcept override;

private:
    void StoreDigest(const AiPerceptionListener& listener,
                     const AiPerceptionComponent& component) noexcept;

    Array<AiTouchEvent> events_;
    OrderedMap<AiPerceptionListenerId, uint8> affiliationFlags_;
};

} // namespace rocks
