#pragma once

#include "ShowcaseTourCamera.h"

#include <Core/Result.h>
#include <World/World.h>

namespace sandbox {

// 조명 확인용 방을 채운다(`Sandbox --engine --window --showcase lighting-room` — Docs/Design/
// LightingRoom.ko.md): 흰 수술실, 천장 등의 면 광원 넷, 스스로 빛나는 띠와 화면. 하늘과 해가
// 없어서 간접광을 켜고 끈 차이가 그대로 보인다.
//
// tour면 네 시점을 천천히 도는 카메라로 시작한다(T 키로 바꾼다). tour가 아니고 focus가 있으면 그
// 시점(wide·table·consoles·lamp)의 자세와 화각으로 서 있는다.
//
// 에셋은 쿠킹 매니페스트의 로직 경로(`/Game/LightingRoom/...` — Programs/Sandbox/SkyCarrierContent
// 쿠킹)로 찾는다. 찾지 못한 에셋은 Error 로그를 남기고 그 자리를 비운다. 게임 스레드에서 populate
// 중에 부른다.
//
// 오류: AssetManager 없음 NotFound, focus가 시점 표에 없음 NotFound(Error 로그), 스폰의 오류.
rocks::Result<void> PopulateLightingRoom(rocks::World& world, bool tour, double tourStart,
                                         const char* focus = nullptr) noexcept;

// 네 시점에서 차례로 천천히 다가가는 투어 카메라다. 켜고 끄기는 ShowcaseTourCamera다.
class LightingRoomTourCamera final : public ShowcaseTourCamera {
    ROCKS_NATIVE_TYPE(LightingRoomTourCamera, rocks::Actor, 0x7c41b8e29f06d35aull,
                      0x93e8504bd17f2c66ull)

public:
    explicit LightingRoomTourCamera(rocks::Allocator& allocator) noexcept
        : ShowcaseTourCamera(allocator, "Lighting room tour") {
    }

    // 투어를 도는 대신 시점 하나에 서 있는다. view는 시점 표의 순번이다. FinishSpawning 전에
    // 정한다.
    void StandAt(rocks::usize view) noexcept {
        standing_ = true;
        standingView_ = view;
    }

protected:
    rocks::Result<ShowcaseTourPose> PoseAt(double seconds) noexcept override;
    double LapSeconds() const noexcept override;
    bool CutsBetween(double from, double to) const noexcept override;

private:
    rocks::usize standingView_ = 0;
    bool standing_ = false;
};

} // namespace sandbox
