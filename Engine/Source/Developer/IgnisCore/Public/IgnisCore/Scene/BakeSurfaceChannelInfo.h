#pragma once

#include <Base/Types.h>
#include <IgnisCore/Scene/BakeSurfaceChannelUse.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>

namespace rocks {

// 채널 하나의 자리와 성분 수다. 채널 다섯을 같은 코드로 도는 곳(표기·검사·이웃 채우기)이 쓴다.
struct BakeSurfaceChannelInfo {
    BakeSurfaceImage BakeSurfaceChannels::* image;
    bool BakeSurfaceChannelUse::* use;
    // 있을 때의 BakeSurfaceImage::components다.
    uint8 components;
};

inline constexpr uint32 BakeSurfaceChannelCount = 5;

// 파일 순서대로의 채널 다섯이다.
//
// 예:
//   for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
//       if (use.*info.use) { Fill(channels.*info.image, info.components); }
//   }
inline constexpr BakeSurfaceChannelInfo BakeSurfaceChannelTable[BakeSurfaceChannelCount] = {
    {&BakeSurfaceChannels::albedo, &BakeSurfaceChannelUse::albedo, 3},
    {&BakeSurfaceChannels::opacity, &BakeSurfaceChannelUse::opacity, 1},
    {&BakeSurfaceChannels::transmission, &BakeSurfaceChannelUse::transmission, 3},
    {&BakeSurfaceChannels::emissive, &BakeSurfaceChannelUse::emissive, 3},
    {&BakeSurfaceChannels::normal, &BakeSurfaceChannelUse::normal, 3},
};

} // namespace rocks
