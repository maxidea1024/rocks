#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierSortie.h"

namespace sandbox {

// 공중 항모 데모의 카메라 투어 경로다(Docs/Design/SkyCarrierDemo.ko.md "카메라 투어"). 장면 여덟을
// 차례로 돌고 장면이 바뀔 때 화면을 자른다. 마지막 셋은 출격이다(SkyCarrierSortie.h). 좌표는 항모
// 원점 기준 cm다(+X 함수, +Y 우현).

// 한 바퀴의 길이(초)다.
double SkyCarrierTourLapSeconds() noexcept;

// 투어 시작에서 seconds 뒤가 몇 번째 장면인지다(한 바퀴마다 되풀이한다).
rocks::uint32 SkyCarrierTourShotAt(double seconds) noexcept;

// 투어 시작에서 seconds 뒤가 출격 장면이면 그 구간과 구간 안의 시각(초)을 채우고 참이다.
bool SkyCarrierTourSortieAt(double seconds, SkyCarrierSortieLeg& leg, double& legSeconds) noexcept;

// 투어 시작에서 seconds 뒤의 자세다. origin은 항모 원점의 월드 위치(cm)다.
ShowcaseTourPose SkyCarrierTourPoseAt(const rocks::Vec3d& origin, double seconds) noexcept;

// 위 경로를 따라가는 투어 카메라다(켜고 끄기는 ShowcaseTourCamera).
class SkyCarrierTourCamera final : public ShowcaseTourCamera {
    ROCKS_NATIVE_TYPE(SkyCarrierTourCamera, rocks::Actor, 0x2d96f1b83ac74e05ull,
                      0xb7405ce1926fd83aull)

public:
    explicit SkyCarrierTourCamera(rocks::Allocator& allocator) noexcept
        : ShowcaseTourCamera(allocator, "Sky carrier tour") {
    }

    void SetOrigin(const rocks::Vec3d& origin) noexcept {
        origin_ = origin;
    }

    // 부상 연출을 맡는 SkyCarrierMotion이다(첫 장면의 시각을 알린다).
    void SetMotion(rocks::ObjectHandle motion) noexcept {
        motion_ = motion;
    }

protected:
    rocks::Result<ShowcaseTourPose> PoseAt(double seconds) noexcept override;
    double LapSeconds() const noexcept override;
    bool CutsBetween(double from, double to) const noexcept override;
    // 부상 장면은 항모를 구름 아래로 보내므로 이어 켤 때도 화면을 자른다.
    bool CutsOnStart(double seconds) const noexcept override;

private:
    rocks::Vec3d origin_;
    rocks::ObjectHandle motion_;
};

} // namespace sandbox
