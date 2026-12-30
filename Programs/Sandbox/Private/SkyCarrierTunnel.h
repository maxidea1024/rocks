#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierCourse.h"
#include "SkyCarrierSpline.h"

#include <Base/Types.h>

namespace sandbox {

// 하늘에 뜬 등 켜진 터널이다(Docs/Design/SkyCarrierDemo.ko.md "터널"). 전투기 두 대가 굽이치는 터널
// 셋을 차례로 지난다: 어두운 안과 밝은 밖을 오가며 자동 노출을 보여 주는 장면이다. 경로는
// tunnel_path.py가 정하고(SkyCarrierTunnelPath.h) 터널은 그 경로를 따라 선다. 상태가 없어 같은
// 시각이면 같은 자세다.
//
// 토막은 배경음악의 4분의 1박마다, 등은 반 박마다 있다. 장면의 길이가 32마디라, 링 코스 앞의
// 16마디를 두 번 되풀이해도 박자가 이어진다.
inline constexpr double SkyCarrierTunnelLoopSeconds = 64.0 * SkyCarrierBeatSeconds;
inline constexpr double SkyCarrierTunnelSeconds = 2.0 * SkyCarrierTunnelLoopSeconds;

// 0번이 카메라가 따르는 전투기, 1번이 앞서 나는 전투기다.
inline constexpr rocks::uint32 SkyCarrierTunnelAircraft = 2;

// 터널을 이루는 메시다. 값은 SkyCarrierTunnelMeshes(SkyCarrierTunnelScene.cpp)의 번호다.
enum class SkyCarrierTunnelMesh : rocks::uint8 {
    WallA,
    WallB,
    // 벽 대신 격자다.
    Open,
    // 토막 사이의 이음 고리다. 뒤의 셋은 등을 달았다.
    Collar,
    LampAmber,
    LampWhite,
    LampRed,
    Mouth,
    Lift
};

// 터널의 한 부품이 놓일 자리다(origin 기준 월드 cm). 앞뒤로 stretch배 늘린다.
struct SkyCarrierTunnelPart {
    SkyCarrierTunnelMesh mesh = SkyCarrierTunnelMesh::Collar;
    SkyCarrierPose pose;
    double stretch = 1.0;
};

// 부품의 수와 index번 부품이다.
rocks::uint32 SkyCarrierTunnelPartCount() noexcept;
SkyCarrierTunnelPart SkyCarrierTunnelPartAt(const rocks::Vec3d& origin,
                                            rocks::uint32 index) noexcept;

// 한 점(origin 기준 cm)이 터널에 얼마나 들어와 있는가다.
struct SkyCarrierTunnelPlace {
    // 0은 밖, 1은 안이다. 입구를 지나며 이어서 바뀐다.
    double inside = 0.0;
    // 가장 가까운 터널까지의 거리(cm)다.
    double distance = 0.0;
};

SkyCarrierTunnelPlace SkyCarrierTunnelPlaceOf(const rocks::Vec3d& local) noexcept;

// 장면의 시작에서 seconds 뒤에 카메라 곁으로 등이 지나가는 세기다: 지나는 순간 1이고 다음 등까지
// 잦아든다. 터널 밖이면 0이다.
double SkyCarrierLampPulse(double seconds) noexcept;

// seconds에서 index번 기체의 자세다(origin 기준 월드 cm).
SkyCarrierPose SkyCarrierTunnelPoseAt(const rocks::Vec3d& origin, rocks::uint32 index,
                                      double seconds) noexcept;

// 터널로 뛰어드는 전투기의 애프터버너 세기다(0은 끔, 불붙는 순간 1을 넘었다가 절반으로 가라앉는다).
double SkyCarrierTunnelBurnerAt(double seconds) noexcept;

// 뒤에서 쫓는 카메라다.
ShowcaseTourPose SkyCarrierTunnelCameraAt(const rocks::Vec3d& origin, double seconds) noexcept;

} // namespace sandbox
