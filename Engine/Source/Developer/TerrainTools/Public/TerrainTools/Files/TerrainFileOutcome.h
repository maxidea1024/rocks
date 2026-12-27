#pragma once

#include <Base/Types.h>

namespace rocks {

// 지형 파일을 읽은 결과다(UE ELandscapeImportResult).
enum class TerrainFileOutcome : uint8 {
    Success,
    // 읽었지만 값이 바라는 것과 다를 수 있다.
    Warning,
    // 읽지 못했다.
    Error
};

} // namespace rocks
