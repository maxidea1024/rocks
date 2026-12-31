#pragma once

#include "SkyCarrierSky.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

// 활공의 컷마다 다른 빛과 색이다(Docs/Design/SkyCarrierGlideJourney.ko.md "빛"과 "색"): 색 보정,
// 해가 볼륨 안개에 뿌리는 빛의 세기, 골짜기 안개의 짙기. 화면을 자르는 프레임에 바꾼다. 스레드:
// World의 게임 스레드 전용이다.

// 컷에 매이지 않는 두 가지다. 컷의 번호(SkyCarrierGlideCutAt) 대신 준다.
// 자유 카메라로 골짜기를 볼 때의 맑은 아침이다.
inline constexpr rocks::uint32 SkyCarrierGlideRoamingLook = 0xFFFFFFFEu;
// 색 보정이 없고 해의 산란이 기본값이다. 항모 장면에서 쓴다. 안개는 보이지 않으므로 그대로 둔다.
inline constexpr rocks::uint32 SkyCarrierGlideNoLook = 0xFFFFFFFFu;

// sky의 해와 화면 효과, fogs(HeightFogComponent)를 look으로 바꾼다. look은 컷의 번호나 위의 둘이다.
// 오류: 없는 컷이면 InvalidArgument, 컴포넌트를 찾지 못하면 그 오류.
rocks::Result<void> SetSkyCarrierGlideLook(rocks::World& world, const SkyCarrierSkyParts& sky,
                                           rocks::Span<const rocks::ObjectHandle> fogs,
                                           rocks::uint32 look) noexcept;

} // namespace sandbox
