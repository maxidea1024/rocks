#pragma once

#include <Base/Guid.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 굽기가 Level 하나에 게시한 조명 자료의 판이다(LevelLightingRegistry::FinishPreview).
struct PublishedLevelLighting {
    ObjectHandle level;
    // LevelLightingData::publishId다.
    Guid publishId;
};

} // namespace rocks
