#pragma once

#include "Sequence.h"

namespace breakwater {

// 게임 스레드의 카메라 상태다. 창이나 World 참조를 갖지 않으며 복제한 상태로도 탐색할 수 있다.
// 마지막 프레임은 카메라 컷이 아니다. 노출과 시간 필터의 이력, 문짝의 최종 위치를 유지한다.
class CameraRig {
public:
    // 재생 중에만 초 단위 시간을 진행한다. 종료 시점의 시선에서 자유 비행으로 넘어간다.
    void Advance(double deltaSeconds) noexcept;

    // 북마크는 즉시 자유 비행을 허용한다. 재생을 다시 시작하려면 0초와 true를 넘긴다.
    void Seek(double seconds, bool play = false) noexcept;

    // 누적 마우스 각도(도)와 카메라 기준 이동 거리(cm)를 적용한다. 재생 중 입력은 무시한다.
    void Fly(double yawDegrees, double pitchDegrees, double forwardCm, double rightCm,
             double upCm) noexcept;

    void Citadel(double seconds, bool play) noexcept;

    void ToggleFlight() noexcept {
        if (playing_) {
            playing_ = false;
        } else {
            Citadel(seconds_, true);
        }
    }

    void TrackDragon() noexcept {
        Citadel(0, false);
        tracking_ = true;
    }
    bool Tracking() const noexcept {
        return tracking_;
    }

    void Riverbank() noexcept {
        Citadel(12, false);
        view_ = {-7100, -600, 410, 1.3, -48, 48};
    }

    void Market(bool riverside) noexcept {
        Citadel(18, false);
        if (riverside) {
            view_ = {-6070, -620, 626, 7, -28, 82};
        } else {
            view_ = {-3830, -893, 605, 9, -32, 86};
        }
    }

    void Overlook() noexcept {
        Citadel(96, false);
        view_ = {-7910, -6800, 3400, -6, 36, 77};
    }

    void Bridge() noexcept {
        Citadel(18, false);
        view_ = {-3710, 2530, 685, -8, -87, 87};
    }

    void Square() noexcept {
        Citadel(18, false);
        view_ = {-3460, -3670, 497, -5, 82, 83};
    }

    void Clouds() noexcept {
        Citadel(18, false);
        view_ = {-9300, -4050, 2040, 13, 24, 83};
    }

    // Shift로 횡이동할 때와 같은 속도로 첨탑 위를 훑고, 마지막 위치에서 자유 시점으로 돌아온다.
    void CloudFlyby() noexcept {
        Clouds();
        Fly(0, 16, 0, -3225, 600);
        flybyRemaining_ = 3.0;
        playing_ = true;
    }

    void Paving() noexcept {
        Citadel(18, false);
        view_ = {-3595, -3570, 475, -22, 97, 79};
    }

    void Pennant() noexcept {
        Citadel(42, false);
        view_ = {700, 1400, 5650, 3, -41, 38};
    }

    void ResetRoom() noexcept {
        Seek(0);
        view_ = {-473, -22, 155, -2, 5, 96};
    }

    void InspectDesk() noexcept {
        Seek(0);
        view_ = {-248, -370, 143, -9, 31, 78};
    }

    void InspectCeramics() noexcept {
        Seek(0);
        view_ = {-357, 265, 73, -24, 11, 48};
    }

    void InspectLounge() noexcept {
        Seek(0);
        view_ = {-443, 51, 143, -4, 42, 71};
    }

    void InspectFinishes() noexcept {
        Seek(0);
        view_ = {108, -294, 131, -4, -5, 73};
    }

    void InspectChrome() noexcept {
        Seek(0);
        view_ = {351, -219, 138, -5, -125, 68};
    }

    void InspectChair() noexcept {
        Seek(0);
        view_ = {-78, -21, 113, -17, -107, 64};
    }

    void InspectPlant() noexcept {
        Seek(0);
        view_ = {-86, -301, 148, -8, -34, 65};
    }

    void InspectWindow() noexcept {
        Seek(0);
        view_ = {-125, -12, 398, -20.74, -52.15, 86};
    }

    void InspectStairs() noexcept {
        Seek(0);
        view_ = {125, -110, 204, -17, 84, 86};
    }

    const Shot& View() const noexcept {
        return view_;
    }

    bool Playing() const noexcept {
        return playing_;
    }

    double Aperture() const noexcept {
        return ApertureAt(seconds_);
    }

    // 컷은 실제 제출한 프레임 한 번에만 적용한다. 최소화 등으로 건너뛴 프레임은 소비하지 않는다.
    bool Cut() const noexcept {
        return cut_;
    }

    void Submitted() noexcept {
        cut_ = false;
    }

private:
    Shot view_ = CameraAt(0);
    double seconds_ = 0;
    double flybyRemaining_ = 0;
    bool playing_ = true;
    bool loop_ = false;
    bool tracking_ = false;
    bool cut_ = true;
};

} // namespace breakwater
