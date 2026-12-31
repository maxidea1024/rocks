#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierSortie.h"

namespace sandbox {

// 공중 항모 데모의 카메라 투어 경로다(Docs/Design/SkyCarrierDemo.ko.md "카메라 투어"). 장면 열을
// 차례로 돌고 장면이 바뀔 때 화면을 자른다. 마지막 다섯은 출격이다(SkyCarrierSortie.h). 좌표는 항모
// 원점 기준 cm다(+X 함수, +Y 우현).

// 한 바퀴의 길이(초)다.
double SkyCarrierTourLapSeconds() noexcept;

// 갑판의 시각이다(Docs/Design/SkyCarrierGlide.ko.md "자리와 시간"). 투어의 시각에서 활공을 뺀
// 것이라, 활공 동안 멈췄다가 이어진다. 승무원, 사출, 가로지르기, 무전이 읽는다.
//
// 한 바퀴의 길이(초)다.
double SkyCarrierDeckLapSeconds() noexcept;

// 투어 시작에서 seconds 뒤가 갑판의 몇 초인지다(한 바퀴 안).
double SkyCarrierDeckLapSecondsAt(double seconds) noexcept;

// 투어 시작에서 seconds 뒤에 배경음악이 있어야 할 곡의 위치(초)다. 터널은 자기 길이만큼 되돌아가
// 같은 마디를 다시 친다(SkyCarrierTunnel.h). 활공이 시작하면 잦아드는 동안 그대로 흐르고, 활공이
// 끝나면 시작한 자리부터 잇는다(SkyCarrierTrack.h).
double SkyCarrierMusicSecondsAt(double seconds) noexcept;

// 투어 시작에서 seconds 뒤가 몇 번째 장면인지다(한 바퀴마다 되풀이한다).
rocks::uint32 SkyCarrierTourShotAt(double seconds) noexcept;

// 투어 시작에서 seconds 뒤가 출격 장면이면 그 구간과 구간 안의 시각(초)을 채우고 참이다.
bool SkyCarrierTourSortieAt(double seconds, SkyCarrierSortieLeg& leg, double& legSeconds) noexcept;

// 투어 시작에서 seconds 뒤가 카메라가 갑판에 붙어 있는 장면이면 참이다. 이 장면의 자세는 배의
// 흔들림을 따라 옮겨야 한다(SkyCarrierMotion::NextShipPose).
bool SkyCarrierTourOnDeckAt(double seconds) noexcept;

// 투어 시작에서 seconds 뒤의 자세다. origin은 항모 원점의 월드 위치(cm)다. 배가 흔들리지 않을 때의
// 자세다.
ShowcaseTourPose SkyCarrierTourPoseAt(const rocks::Vec3d& origin, double seconds) noexcept;

// 갑판 승무원 한 사람을 찍는 고정 시점이다(DOF). 투어의 seconds부터 시간은 그대로 흐르고 카메라만
// 서 있으므로, 같은 인자로 실행하면 언제나 같은 동작이 찍힌다.
struct SkyCarrierPortrait {
    double seconds;
    ShowcaseTourPose pose;
};

// name(shooter·director·checker)의 시점을 out에 채우고 참이다. 모르는 이름이면 거짓이다.
bool SkyCarrierPortraitOf(rocks::StringView name, const rocks::Vec3d& origin,
                          SkyCarrierPortrait& out) noexcept;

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

    // 카메라를 pose에 세워 둔다(배와 함께 흔들린다). 투어의 시각과 갑판의 연기는 그대로 흐른다.
    void SetStill(const ShowcaseTourPose& pose) noexcept {
        still_ = true;
        stillPose_ = pose;
    }

    // 투어를 움직인 뒤 그 장면의 설정(구름 표본 간격, Radia의 빠른 카메라)을 넣는다.
    void OnTick(const rocks::TickContext& context) noexcept override;
    // 바꾼 설정을 되돌린다.
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

protected:
    rocks::Result<ShowcaseTourPose> PoseAt(double seconds) noexcept override;
    double LapSeconds() const noexcept override;
    bool CutsBetween(double from, double to) const noexcept override;
    // 부상 장면은 항모를 구름 아래로 보내므로 이어 켤 때도 화면을 자른다.
    bool CutsOnStart(double seconds) const noexcept override;

private:
    // 출격 구간 leg(SkyCarrierSortieLeg의 값, 구간 밖이면 -1)의 설정을 범위 임시 변경 층에 넣고
    // 앞 구간의 것은 뺀다. 같은 구간이면 무동작이다.
    void ApplySettings(rocks::int32 leg) noexcept;

    rocks::Vec3d origin_;
    rocks::ObjectHandle motion_;
    // 이번 tick에서 흐른 시간(초)이다.
    double deltaSeconds_ = 0.0;
    bool still_ = false;
    ShowcaseTourPose stillPose_;
    // 설정을 넣어 둔 구간이다. -1이면 넣은 것이 없다.
    rocks::int32 settingsLeg_ = -1;
};

// tour가 가리키는 투어 카메라의 시각(초)이다. 투어가 꺼져 있거나, 시작을 기다리거나, 카메라가
// 없으면 -1이다.
double SkyCarrierTourSecondsIn(rocks::World& world, rocks::ObjectHandle tour) noexcept;

// 투어가 화면을 맡고 있으면 참이다. 시작을 기다리는 동안도 참이고, 자유 이동 중이거나 카메라가
// 없으면 거짓이다.
bool SkyCarrierTourActiveIn(rocks::World& world, rocks::ObjectHandle tour) noexcept;

// 시작을 기다리는 투어를 시작한다.
void ReleaseSkyCarrierTour(rocks::World& world) noexcept;

} // namespace sandbox
