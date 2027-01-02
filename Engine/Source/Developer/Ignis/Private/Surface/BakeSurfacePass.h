#pragma once

#include "BakeSurfaceRoots.h"

#include <Base/Types.h>
#include <IgnisCore/Scene/BakeSurfaceChannelUse.h>

namespace rocks::bake_surface {

// 한 번에 평가하는 채널 묶음이다. 한 변이 같은 채널끼리 한 pass다.
struct BakeSurfacePass {
    // 이 pass가 채우는 채널이다.
    BakeSurfaceChannelUse channels;
    // 인스턴스 공간에서 평가한다((인스턴스, section)마다). 아니면 재질 공간이고 조합마다 한 번이다.
    bool isInstanced = false;
    // 재질 공간의 한 변(texel)이다. 인스턴스 공간은 0이다(크기는 표면마다 다르다).
    uint32 size = 0;
    // 채널이 읽는 결과만 남긴 값이다(평가기 Prepare의 뿌리).
    BakeSurfaceRoots roots;
};

} // namespace rocks::bake_surface
