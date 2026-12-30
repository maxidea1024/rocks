#pragma once

#include <Base/Types.h>

namespace rocks {

// sprite 렌더러 정보 포트가 렌더러에서 복사한 값이다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.3절). enum은 값(int32), subImageSize는 float로 바꾼
// 값이다.
struct PlumeSpriteRendererInfoValues {
    bool valid = false;
    int32 sourceMode = 0;
    int32 alignment = 0;
    int32 facing = 0;
    bool subImageBlend = false;
    float subImageSize[2] = {};
};

} // namespace rocks
