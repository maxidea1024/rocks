#pragma once

#include "MaterialShowcaseTour.h"
#include "ShowcaseTourCamera.h"

namespace sandbox {

// 머티리얼 쇼케이스 롤러코스터 탑승 카메라다(Docs/Design/MaterialSystem 20.24절). 궤도 스플라인 위
// 탑승 자세(MaterialShowcaseRidePoseAt — 레일 + 좌석 높이, 진행 방향, 기울임)를 따라가고, 켜고 끄는
// 동작은 ShowcaseTourCamera다. 탑승은 역 정차부터 시작해 한 바퀴마다 정차로 돌아온다(루프).
//
// 사용 예(맵 채우기 — 스폰 뒤 FinishSpawning 전에 궤도와 시작 상태를 정한다):
//   auto tour = world.SpawnActorDeferred<MaterialShowcaseTourCamera>();
//   world.With<MaterialShowcaseTourCamera>(tour.Value(), [&](MaterialShowcaseTourCamera& camera)
//       noexcept { camera.SetTrack(spline, ride); camera.SetStartActive(true); });
//   world.FinishSpawning(tour.Value());
//
// 스레드: World의 게임 스레드 전용이다.
class MaterialShowcaseTourCamera final : public ShowcaseTourCamera {
    ROCKS_NATIVE_TYPE(MaterialShowcaseTourCamera, rocks::Actor, 0x3b8e6d1fa4c27950ull,
                      0x8d14c7e05a9f3b62ull)

public:
    explicit MaterialShowcaseTourCamera(rocks::Allocator& allocator) noexcept
        : ShowcaseTourCamera(allocator, "Material showcase ride") {
    }

    // 탈 궤도(같은 World의 SplineComponent)와 그 속도 계획이다. FinishSpawning 전에 정한다.
    void SetTrack(rocks::ObjectHandle track, const MaterialShowcaseRide& ride) noexcept {
        track_ = track;
        ride_ = ride;
    }

protected:
    rocks::Result<ShowcaseTourPose> PoseAt(double seconds) noexcept override;
    double LapSeconds() const noexcept override;

private:
    rocks::ObjectHandle track_;
    MaterialShowcaseRide ride_;
};

} // namespace sandbox
