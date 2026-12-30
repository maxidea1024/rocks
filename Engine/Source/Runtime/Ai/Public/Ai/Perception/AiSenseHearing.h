#pragma once

#include <Ai/Perception/AiNoiseEvent.h>
#include <Ai/Perception/AiSense.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Text/StringView.h>

namespace rocks {

// hearing 감각이다(UE UAISense_Hearing — Docs/Design/AiRuntime 9.13절). World 소음 처리기와
// ReportNoiseEvent가 넣은 소음을 다음 갱신에 listener마다 범위·소속으로 걸러 지연 자극으로 넘긴다
// (지연 = 거리 / 소리 속도, 기본 0 — 지연 0도 다음 Tick에 닿는다).
//
// 사용 예:
//   AiSenseHearing::ReportNoiseEvent(world, location, 1.0f, instigator);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API AiSenseHearing final : public AiSense {
public:
    static constexpr StringView SenseTypeName = "Hearing";

    AiSenseHearing(AiPerceptionSystem& system, AiSenseId id) noexcept;

    // 소음을 넣고 다음 Tick에 갱신한다(UE RegisterEvent). 오류: 할당 실패(Error 로그).
    void RegisterEvent(const AiNoiseEvent& event) noexcept;

    // world의 hearing 감각에 소음을 보고한다(UE ReportNoiseEvent). 시스템·감각이 없으면 아무것도
    // 하지 않는다(듣는 쪽이 없다).
    static void ReportNoiseEvent(World& world, const Vec3d& location, float loudness = 1.0f,
                                 ObjectHandle instigator = {}, float maxRange = 0.0f,
                                 Name tag = Name()) noexcept;

    void OnNewListener(const AiPerceptionListener& listener,
                       const AiPerceptionComponent& component) noexcept override;
    void OnListenerUpdate(const AiPerceptionListener& listener,
                          const AiPerceptionComponent& component) noexcept override;
    void OnListenerRemoved(const AiPerceptionListener& listener) noexcept override;

    // 대기 소음 수다(시험).
    usize PendingEventCount() const noexcept {
        return events_.Size();
    }

protected:
    float Update() noexcept override;

private:
    struct Digest {
        float hearingRangeSq = -1.0f;
        uint8 affiliationFlags = 0;
    };

    void StoreDigest(const AiPerceptionListener& listener,
                     const AiPerceptionComponent& component) noexcept;

    Array<AiNoiseEvent> events_;
    OrderedMap<AiPerceptionListenerId, Digest> digests_;
};

} // namespace rocks
