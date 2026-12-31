#pragma once

#include "SkyCarrierBoost.h"
#include "SkyCarrierCrewWind.h"
#include "SkyCarrierPanel.h"
#include "SkyCarrierRig.h"
#include "SkyCarrierSpline.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <World/Actor.h>

namespace sandbox {

// 비행하는 기체 하나의 경로다(Docs/Design/SkyCarrierDemo.ko.md "장면"). 항모는 제자리에 있고 구름이
// 흐르므로 경로는 항모에 대한 상대 운동이다. 위치는 center + (cos, sin, sin 2배) 진동이다.
struct SkyCarrierPath {
    // 월드 cm 중심과 축별 진폭이다.
    rocks::Vec3d center;
    rocks::Vec3d amplitude;
    // 한 바퀴 시간(초)과 시작 위상(0–1)이다.
    double periodSeconds = 60.0;
    double phase = 0.0;
    // 참이면 경로 방향을 바라보며 돌고(선회), 거짓이면 기수를 +X로 두고 떠다닌다(편대·정지 비행).
    bool followsPath = false;
    // 참이면 항모와 함께 구름 속에서 떠오르고(SkyCarrierRiseAt), 그때 항모보다 riseLead초 앞선다.
    bool risesWithShip = false;
    double riseLead = 0.0;
};

// 투어의 부상 장면 길이(초)다. 투어는 이때 장면을 자르고 항모를 제자리로 보낸다.
inline constexpr double SkyCarrierRiseSeconds = 28.0;
// 자르지 않고 두면 항모가 제자리(순항 고도)에 닿는 시각(초)이다. 부상 장면 도중 자유 이동으로
// 바꾸면 여기까지 이어서 올라간다.
inline constexpr double SkyCarrierSettledSeconds = 88.0;

// 부상을 시작하고 seconds 뒤에 항모가 제자리보다 얼마나 아래(음수 cm)에 있는가다. 구름 바다 바로
// 아래에서 떠올라 구름 위로 나온다. 끊김 없이 이어지며 SkyCarrierSettledSeconds부터는 0이다.
double SkyCarrierRiseAt(double seconds) noexcept;

// seconds에서 path 위의 자세다. 옆 가속만큼 안쪽으로 기울인다(정지 비행은 움직이는 쪽으로).
SkyCarrierPose SkyCarrierPoseAt(const SkyCarrierPath& path, double seconds) noexcept;

// 항모의 느린 흔들림과 비행 기체를 게임 시간으로 움직이는 Actor다. 상태를 쌓지 않아 같은 시각이면
// 같은 화면이다. 팬·로터의 회전은 각 액터의 RotatingMovementComponent가 맡는다.
//
// 사용 예(맵 채우기 — FinishSpawning 전에 등록한다):
//   world.With<SkyCarrierMotion>(motion, [&](SkyCarrierMotion& value) noexcept {
//       value.SetShip(shipRoot, shipLocation); (void)value.AddAircraft(root, path); });
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierMotion final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierMotion, rocks::Actor, 0x71c0a94be5d2386full, 0x9a3e58d7106fb42cull)

public:
    explicit SkyCarrierMotion(rocks::Allocator& allocator) noexcept;

    // 흔들 항모의 root와 그 제자리(월드 cm)다.
    void SetShip(rocks::ObjectHandle root, const rocks::Vec3d& location) noexcept {
        ship_ = root;
        shipLocation_ = location;
    }

    // 이번 프레임의 부상 시각과 투어 한 바퀴 안의 시각, 갑판의 시각(SkyCarrierDeckLapSecondsAt)을
    // 정한다(초). 출격은 투어의 시각을, 갑판과 가로지르기는 갑판의 시각을 따른다.
    // 가로지르기(SkyCarrierFlyby.h)와 부상이 카메라와 맞도록 켜진 투어가 프레임마다, 이 액터의
    // OnTick보다 먼저 부른다(맵이 AddTickPrerequisite로 순서를 건다). 부르지 않은 프레임은 게임
    // 시간으로 이어진다: 항모는 제자리까지 올라간다. 처음 부상 시각은 끝난 상태(제자리)다.
    void SetTourSeconds(double riseSeconds, double tourSeconds, double deckSeconds) noexcept {
        riseSeconds_ = riseSeconds;
        tourSeconds_ = tourSeconds;
        lapSeconds_ = deckSeconds;
        tourDriven_ = true;
    }

    // 기체는 움직이는 부품까지 rig로 받아 자세에 맞는 조종면·바퀴·화염을 함께 움직인다.
    //
    // 카메라 앞을 가로지르는 기체를 더한다. 더한 순서가 wing 번호다(SkyCarrierFlybyWings까지).
    // 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddFlyby(const SkyCarrierRig& rig) noexcept;

    // 출격하는 기체를 더한다. 더한 순서가 SkyCarrierSortieAt의
    // 번호다(SkyCarrierSortieAircraft까지). 메시가 없는 자리는 root가 빈 rig를 더해 번호를 지킨다.
    // 켜진 투어가 시각을 정하는 프레임에만 보인다. 0번의 조종석 계기도 그 비행을 따른다. 오류: 목록
    // 할당 실패 OutOfMemory, 계기를 만들지 못하면 그 오류.
    rocks::Result<void> AddSortie(const SkyCarrierRig& rig) noexcept;

    // 갑판에 서서 뒷문을 여닫는 강습기를 더한다. root는 항모에 붙어 있어야 한다. 오류: 목록 할당
    // 실패 OutOfMemory.
    rocks::Result<void> AddParked(const SkyCarrierRig& rig) noexcept;

    // 사출 레일의 전투기를 더한다(SkyCarrierCatapult.h). wheels는 바퀴를 내린 기체, clean은 접은
    // 기체이고 둘 중 하나만 보인다. 항모에 붙이지 않는다. 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddCatapult(const SkyCarrierRig& wheels,
                                    const SkyCarrierRig& clean) noexcept;

    // 갑판 승무원의 SkeletalMeshComponent를 더한다. 클립의 위치를 사출과 같은 주기 시각으로 맞춘다.
    // 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddCrew(rocks::ObjectHandle mesh) noexcept;

    // 포탑의 몸통과 포신의 root를 더한다. 더한 순서가 SkyCarrierTurrets의 번호다. 몸통은 항모에,
    // 포신은 몸통에 붙어 있어야 한다. 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddTurret(rocks::ObjectHandle house, rocks::ObjectHandle guns) noexcept;

    // 링 코스의 고리를 더한다. 처음 SkyCarrierCourseRings개가 기다리는 고리이고, 그 뒤로 둘씩
    // 다음에 지날 고리, 박자를 세며 거기로 조여드는 고리, 방금 지나 퍼지는 고리다
    // (SkyCarrierRingSlots개). 투어의 링 코스에서만 보인다. 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddRing(rocks::ObjectHandle root) noexcept;

    // 도약의 파동 고리(SkyCarrierBoost::Waves개까지)와 수증기 원뿔을 더한다. 오류는
    // SkyCarrierBoost와 같다.
    rocks::Result<void> AddBoostWave(rocks::ObjectHandle mesh) noexcept;
    rocks::Result<void> SetBoostVapor(rocks::ObjectHandle mesh) noexcept;

    // 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddAircraft(const SkyCarrierRig& rig, const SkyCarrierPath& path) noexcept;

    // 이번 프레임의 OnTick이 놓을 항모의 자세다. 이 액터보다 먼저 tick하는 투어 카메라가 갑판에
    // 붙어 움직이려고 읽는다. deltaSeconds는 그 카메라가 받은 프레임 시간이다.
    SkyCarrierPose NextShipPose(double deltaSeconds) const noexcept {
        return ShipPoseAt(seconds_ + deltaSeconds);
    }

    void OnTick(const rocks::TickContext& context) noexcept override;

private:
    struct Aircraft {
        SkyCarrierRig rig;
        SkyCarrierPath path;
    };

    // 정해진 시각에만 보이는 기체나 고리다.
    struct Visitor {
        SkyCarrierRig rig;
        bool shown = true;
    };

    // 항모의 이번 프레임 자세를 놓고 돌려준다.
    SkyCarrierPose PlaceShip() noexcept;
    // 게임 시간 seconds의 흔들림과 지금 부상 시각의 높이를 더한 항모의 자세다.
    SkyCarrierPose ShipPoseAt(double seconds) const noexcept;
    void UpdateFlybys() noexcept;
    // 사출 레일의 전투기와 승무원이다. ship은 항모의 자세다.
    void UpdateDeck(const SkyCarrierPose& ship) noexcept;
    // 출격 장면의 기체들이다. ship은 항모의 자세다.
    void UpdateSortie(bool touring, const SkyCarrierPose& ship) noexcept;

    struct Turret {
        rocks::ObjectHandle house;
        rocks::ObjectHandle guns;
    };

    // 고리를 놓는다. seconds는 링 코스의 시각이고 음수면 모두 숨긴다.
    void UpdateRings(double seconds) noexcept;
    void PlaceRing(rocks::usize index, bool shown, const SkyCarrierPose& pose,
                   double radius) noexcept;
    // visitor는 항모 가까이 나는 기체의 항모 기준 위치(cm)이고 없으면 null이다.
    void AimTurrets(const rocks::Vec3d* visitor) noexcept;

    // root와 거기 붙은 것(화염)을 보이거나 숨긴다.
    void Show(Visitor& visitor, bool shown) noexcept;

    // 실패는 이어지는 동안 한 번만 Error 로그로 남긴다.
    void Check(const rocks::Result<void>& moved) noexcept;

    // root를 옮긴다.
    void Place(rocks::ObjectHandle root, const rocks::Vec3d& location,
               const rocks::Quatd& rotation) noexcept;

    rocks::ObjectHandle ship_;
    rocks::Vec3d shipLocation_;
    rocks::Array<Aircraft> aircraft_;
    rocks::Array<Visitor> flybys_;
    rocks::Array<Visitor> sortie_;
    rocks::Array<SkyCarrierRig> parked_;
    // 바퀴를 내린 기체와 접은 기체의 차례다.
    rocks::Array<Visitor> catapult_;
    rocks::Array<rocks::ObjectHandle> crew_;
    SkyCarrierCrewWind crewWind_;
    SkyCarrierPanel panel_;
    SkyCarrierBoost boost_;
    rocks::Array<Visitor> rings_;
    rocks::Array<Turret> turrets_;
    double seconds_ = 0.0;
    // 투어 한 바퀴 안의 시각과 갑판의 시각이다.
    double tourSeconds_ = 0.0;
    double lapSeconds_ = 0.0;
    double riseSeconds_ = SkyCarrierSettledSeconds;
    // 투어가 이번 프레임의 시각을 정했는가다(OnTick이 쓰고 내린다).
    bool tourDriven_ = false;
    bool placeFailed_ = false;
};

} // namespace sandbox
