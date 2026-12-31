#pragma once

#include "ShowcaseTourCamera.h"
#include "SkyCarrierGlidePath.h"
#include "SkyCarrierSpline.h"

#include <Base/Types.h>

namespace sandbox {

// 골짜기 활공이다(Docs/Design/SkyCarrierGlideJourney.ko.md "컷"). 강습기가 구름 아래로 내려가 산과
// 호수 사이를 길을 따라 난다. 컷마다 경로가 따로라 컷이 바뀔 때 화면을 자른다. 골짜기 땅은 항모
// 바로 아래에 있고 자리는 모두 월드 cm다. 상태가 없어 같은 시각이면 같은 자세다. 조절점은
// SkyCarrierGlidePath.h에 있다.

// 골짜기 좌표(m, 땅 모서리가 (0, 0))를 월드 자리(cm)로 바꾼다.
rocks::Vec3d SkyCarrierValleyToWorld(const rocks::Vec3d& metres) noexcept;

inline constexpr rocks::uint32 SkyCarrierGlideCutCount =
    static_cast<rocks::uint32>(sizeof(SkyCarrierGlideCuts) / sizeof(SkyCarrierGlideCuts[0]));

// 활공 시작에서 seconds 뒤가 몇 번째 컷인지다. 활공 밖의 시각은 첫 컷과 마지막 컷이다.
rocks::uint32 SkyCarrierGlideCutAt(double seconds) noexcept;

// cut이 시작하는 시각(초)이다. cut이 SkyCarrierGlideCutCount이면 활공의 끝이다.
double SkyCarrierGlideCutStart(rocks::uint32 cut) noexcept;

// 활공 시작에서 seconds 뒤의 강습기 자세다.
SkyCarrierPose SkyCarrierGlidePoseAt(double seconds) noexcept;

// 활공 시작에서 seconds 뒤의 카메라다.
ShowcaseTourPose SkyCarrierGlideCameraAt(double seconds) noexcept;

} // namespace sandbox
