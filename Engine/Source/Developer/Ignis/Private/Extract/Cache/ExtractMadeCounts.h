#pragma once

#include <Base/Types.h>

namespace rocks::bake_extract {

// 마지막 추출이 새로 만든 수다. 간직한 것을 쓴 것은 세지 않는다. 시험과 추출 시간의 Log가 읽는다.
struct ExtractMadeCounts {
    // 읽은 메시와, 그 LOD의 UV 검사·대조다.
    uint32 meshes = 0;
    uint32 meshChecks = 0;
    uint32 bentMeshes = 0;
    // 하늘과 광원의 텍스처다.
    uint32 textures = 0;
    uint32 materials = 0;
    uint32 translations = 0;
    uint32 materialTextures = 0;
    uint32 skies = 0;

    friend bool operator==(const ExtractMadeCounts&, const ExtractMadeCounts&) noexcept = default;
};

} // namespace rocks::bake_extract
