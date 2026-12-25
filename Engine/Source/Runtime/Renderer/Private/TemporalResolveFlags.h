#pragma once

#include <Base/Types.h>

// temporal resolve 셰이더들(PostTemporalAA.rsf·DepthOfFieldTemporal.rsf)이 같이 쓰는 마커 bit와
// 양자화 프레임 주기(UE StateFrameIndexMod8)다. 번호는 두 셰이더와 같다.
namespace rocks::render::temporal_resolve {

inline constexpr uint32 QuantizationPeriod = 8;
inline constexpr uint32 FlagCut = 1;
inline constexpr uint32 FlagExposure = 2;
inline constexpr uint32 FlagNoVelocity = 4;
inline constexpr uint32 FlagAlpha = 8;
// 장면 스텐실의 responsive AA bit를 읽는다(PostTemporalAA.rsf만).
inline constexpr uint32 FlagResponsive = 16;

} // namespace rocks::render::temporal_resolve
