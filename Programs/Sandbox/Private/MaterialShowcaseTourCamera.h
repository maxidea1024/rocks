#pragma once

#include "MaterialShowcaseTour.h"

#include <World/Actor.h>

namespace sandbox {

// 머티리얼 쇼케이스 롤러코스터 탑승 카메라다(Docs/Design/MaterialSystem 20.24절 — UE ACameraActor
// 역할. UE는 SceneComponent root에 CameraComponent를 붙이고, 여기서는 CameraComponent가 root다).
// root CameraComponent를 궤도 스플라인 위 탑승 자세(MaterialShowcaseRidePoseAt — 레일 + 좌석 높이,
// 진행 방향, 기울임)로 움직이고, 켜져 있으면 첫 로컬 PlayerController의 view target이 이 액터다.
// T 키가 투어 ↔ 자유 이동을 바꾼다: 켜면 view target을 1초 EaseInOut으로 넘겨받고, 끄면 pawn을 지금
// 자세로 옮긴 뒤 view target을 pawn으로 바로 돌려준다. 탑승 시간은 켜진 동안의 게임 시간이다(pause면
// 멈추고, 다시 켜면 이어 간다). 탑승은 역 정차부터 시작해 한 바퀴마다 정차로 돌아온다(루프).
// pause 중에도 tick해 T 키를 받는다. 실패(view target·pawn 이동·궤도 조회)는 Error 로그로 남긴다.
//
// 사용 예(맵 채우기 — 스폰 뒤 FinishSpawning 전에 궤도와 시작 상태를 정한다):
//   auto tour = world.SpawnActorDeferred<MaterialShowcaseTourCamera>();
//   world.With<MaterialShowcaseTourCamera>(tour.Value(), [&](MaterialShowcaseTourCamera& camera)
//       noexcept { camera.SetTrack(spline, ride); camera.SetStartActive(true); });
//   world.FinishSpawning(tour.Value());
//
// 스레드: World의 게임 스레드 전용이다.
class MaterialShowcaseTourCamera final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(MaterialShowcaseTourCamera, rocks::Actor, 0x3b8e6d1fa4c27950ull,
                      0x8d14c7e05a9f3b62ull)

public:
    explicit MaterialShowcaseTourCamera(rocks::Allocator& allocator) noexcept;

    // 첫 로컬 PlayerController가 생기면 바로 투어를 켤지다(`--showcase-tour` — 역 정차부터 탄다).
    // FinishSpawning 전에 정한다.
    void SetStartActive(bool active) noexcept {
        startActive_ = active;
    }

    // 탈 궤도(같은 World의 SplineComponent)와 그 속도 계획이다. FinishSpawning 전에 정한다.
    void SetTrack(rocks::ObjectHandle track, const MaterialShowcaseRide& ride) noexcept {
        track_ = track;
        ride_ = ride;
    }

    // 투어가 켜져 view target을 가졌는가다.
    bool IsActive() const noexcept {
        return active_;
    }

    // root CameraComponent를 붙인다. 오류: Component 추가·root 지정의 오류.
    rocks::Result<void> OnAwake() noexcept override;

    // 투어 시간을 올리고 카메라를 경로 자세로 옮긴 뒤 T 키와 시작 상태를 처리한다.
    void OnTick(const rocks::TickContext& context) noexcept override;

private:
    // 첫 로컬 PlayerController를 찾아 둔다(없으면 null — 아직 Login 전).
    rocks::ObjectHandle FindLocalController() noexcept;
    void Activate(rocks::ObjectHandle controller, double blendSeconds) noexcept;
    void Deactivate(rocks::ObjectHandle controller) noexcept;
    // 지금 탑승 시간의 자세다. 궤도를 읽지 못하면 Error 로그(이어지는 동안 한 번)와 실패다.
    rocks::Result<MaterialShowcaseTourPose> CurrentPose() noexcept;
    void MoveTo(const MaterialShowcaseTourPose& pose) noexcept;

    rocks::ObjectHandle controller_;
    rocks::ObjectHandle track_;
    MaterialShowcaseRide ride_;
    double tourSeconds_ = 0.0;
    // 지난 궤도 조회가 실패했는가다(실패 로그를 이어지는 동안 한 번만 남긴다).
    bool poseFailed_ = false;
    bool startActive_ = false;
    bool startHandled_ = false;
    bool active_ = false;
    // 지난 MoveTo가 실패했는가다(실패 로그를 이어지는 동안 한 번만 남긴다).
    bool moveFailed_ = false;
};

} // namespace sandbox
