#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/Actor.h>

namespace sandbox {

// 투어 카메라가 초점을 맞추는 방식이다(DOF — PostProcessSettings의 Lens). focusDistance가 0이면
// 화면 전체가 또렷하고 나머지 값은 쓰지 않는다.
struct ShowcaseTourLens {
    // 초점 거리(cm)다.
    double focusDistance = 0.0;
    // 조리개 값(f-stop)과 센서 폭(mm)이다. 시야가 같아도 값이 작거나 센서가 넓으면 더 흐리다.
    double aperture = 2.8;
    double sensorWidth = 36.0;
    // 이 시점에서 씬의 자동 노출 보정(EV) 대신 쓰는 값이다. 0이면 씬의 값을 그대로 쓴다.
    double exposureBias = 0.0;
};

// 투어 카메라의 한 시점 자세다(위치 cm, 회전 도 — UE 좌표, 수평 시야 도).
struct ShowcaseTourPose {
    rocks::Vec3d location;
    rocks::Rotator<double> rotation;
    double fieldOfView = 80.0;
    ShowcaseTourLens lens;
};

// 쇼케이스 자동 투어 카메라의 공용 부분이다(MaterialSystem 20.24절·SkyCarrierDemo — UE ACameraActor
// 역할). root CameraComponent를 PoseAt이 준 자세로 움직이고, 켜져 있으면 첫 로컬 PlayerController의
// view target이 이 액터다. T 키가 투어 ↔ 자유 이동을 바꾼다: 켜면 view target을 1초 EaseInOut으로
// 넘겨받고(CutsOnStart면 바로), 끄면 pawn을 지금 자세로 옮긴 뒤 view target을 pawn으로 바로
// 돌려준다. 투어 시간은 켜진 동안의 게임 시간이다(pause면 멈추고, 다시 켜면 이어 간다). pause
// 중에도 tick해 T 키를 받는다. 실패(view target·pawn 이동·자세 조회)는 Error 로그로 남긴다.
//
// 파생 클래스는 PoseAt과 LapSeconds를 채우고 ROCKS_NATIVE_TYPE의 기반으로 rocks::Actor를 적는다(이
// 클래스는 등록하지 않는 C++ 기반이다).
//
// 스레드: World의 게임 스레드 전용이다.
class ShowcaseTourCamera : public rocks::Actor {
public:
    // label은 로그 문장의 주어다(정적 문자열 — 예 "Material showcase ride").
    ShowcaseTourCamera(rocks::Allocator& allocator, const char* label) noexcept;

    // 첫 로컬 PlayerController가 생기면 바로 투어를 켤지다(`--showcase-tour`). seconds는 투어를
    // 시작하는 시각이다(`--showcase-tour-start` — 뒤쪽 장면을 바로 본다). FinishSpawning 전에
    // 정한다.
    void SetStartActive(bool active, double seconds = 0.0) noexcept {
        startActive_ = active;
        tourSeconds_ = seconds;
    }

    // 투어 화면을 시작 시각에 붙잡아 두는가다(`--showcase-wait-start`). 붙잡은 동안 투어 시간이
    // 흐르지 않고 T 키를 받지 않는다.
    void SetHeld(bool held) noexcept {
        held_ = held;
    }

    bool IsHeld() const noexcept {
        return held_;
    }

    // 투어가 켜져 view target을 가졌는가다.
    bool IsActive() const noexcept {
        return active_;
    }

    // 투어를 시작하고 지난 시각(초)이다(한 바퀴를 넘으면 계속 커진다).
    double TourSeconds() const noexcept {
        return tourSeconds_;
    }

    // root CameraComponent를 붙인다. 오류: Component 추가·root 지정의 오류.
    rocks::Result<void> OnAwake() noexcept override;

    // 투어 시간을 올리고 카메라를 경로 자세로 옮긴 뒤 T 키와 시작 상태를 처리한다.
    void OnTick(const rocks::TickContext& context) noexcept override;

protected:
    // 투어 시작에서 seconds 뒤의 자세다(한 바퀴를 넘으면 되풀이한다).
    virtual rocks::Result<ShowcaseTourPose> PoseAt(double seconds) noexcept = 0;
    // 한 바퀴의 길이(초)다.
    virtual double LapSeconds() const noexcept = 0;
    // from과 to 사이에 장면이 바뀌는가다(바뀌면 시간 누적 효과를 끊는 camera cut을 알린다).
    virtual bool CutsBetween(double from, double to) const noexcept;
    // seconds에서 투어를 켜면 1초 blend 대신 화면을 자르는가다(기본 거짓). 켜는 순간 장면이 크게
    // 바뀌는 투어가 참을 준다.
    virtual bool CutsOnStart(double seconds) const noexcept;

private:
    // 첫 로컬 PlayerController를 찾아 둔다(없으면 null — 아직 Login 전).
    rocks::ObjectHandle FindLocalController() noexcept;
    void Activate(rocks::ObjectHandle controller, double blendSeconds) noexcept;
    void Deactivate(rocks::ObjectHandle controller) noexcept;
    // 지금 투어 시간의 자세다. 얻지 못하면 Error 로그(이어지는 동안 한 번)와 실패다.
    rocks::Result<ShowcaseTourPose> CurrentPose() noexcept;
    void MoveTo(const ShowcaseTourPose& pose) noexcept;
    void NotifyCameraCut(rocks::ObjectHandle controller) noexcept;

    const char* label_;
    rocks::ObjectHandle controller_;
    double tourSeconds_ = 0.0;
    // 지난 자세 조회·MoveTo가 실패했는가다(실패 로그를 이어지는 동안 한 번만 남긴다).
    bool poseFailed_ = false;
    bool moveFailed_ = false;
    bool startActive_ = false;
    bool startHandled_ = false;
    bool active_ = false;
    bool held_ = false;
};

} // namespace sandbox
