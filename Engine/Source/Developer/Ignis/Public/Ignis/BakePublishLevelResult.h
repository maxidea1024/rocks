#pragma once

#include <Base/Guid.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks {

// Level 하나의 게시 결과다(Docs/Design/Ignis 14.16.2절).
struct ROCKS_IGNIS_API BakePublishLevelResult {
    BakePublishLevelResult() noexcept;
    BakePublishLevelResult(BakePublishLevelResult&&) noexcept = default;
    BakePublishLevelResult& operator=(BakePublishLevelResult&&) noexcept = default;

    // Level과 그 LevelLightingData의 에셋 id다. 자료를 정하기 전에 실패했으면 data가 비어 있다.
    AssetId level;
    AssetId data;
    // LevelLightingData를 저장했다. 참이 된 뒤에는 되돌리지 않는다.
    bool isPublished = false;
    // 저장한 자료의 LevelLightingData::publishId다. 저장하지 않았으면 비어 있다.
    Guid publishId;
    // 처음 구웠거나 다른 Level과 자료를 함께 가리키고 있어 LevelAsset.lightingData를 바꿨다.
    // Level 패키지가 열려 있고 바뀐 상태다. 저장은 부르는 쪽이 한다.
    bool isLevelModified = false;
    // None이 아니면 실패했다. failedPath는 실패한 패키지의 논리 경로다.
    ErrorCode error = ErrorCode::None;
    String failedPath;
};

} // namespace rocks
