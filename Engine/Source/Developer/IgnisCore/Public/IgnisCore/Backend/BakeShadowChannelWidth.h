#pragma once

#include <Core/Containers/Span.h>
#include <IgnisCore/Backend/BakeShadowLight.h>
#include <IgnisCore/Scene/BakeLight.h>

namespace rocks::ignis {

// 정적 그림자 단위의 채널 값을 읽는 반그림자 폭이다(Docs/Design/Ignis 14.15.7절). 채널에 값을 쓴
// 광원 가운데 가장 넓은 폭이고, 굽기는 다른 광원의 값을 이 폭에 맞춰 적는다. 그림자를 끈
// 광원(Unshadowed)만 있거나 쓴 광원이 없으면 1이다.
//
// shadows는 그 단위의 광원 목록(BakeShadowUnitData::lights), lights는 BakeScene::lights다.
ROCKS_IGNISCORE_API float BakeShadowChannelWidth(Span<const BakeLight> lights,
                                                 Span<const BakeShadowLight> shadows,
                                                 uint32 channel) noexcept;

} // namespace rocks::ignis
