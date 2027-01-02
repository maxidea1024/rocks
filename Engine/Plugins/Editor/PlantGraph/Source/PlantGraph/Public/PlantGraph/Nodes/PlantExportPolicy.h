#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 내보낼 자리에 같은 종류의 에셋이 있을 때 하는 일이다(Docs/Design/Foliage 19.4절 — UE
// EPVAssetReplacePolicy).
ROCKS_ENUM()
enum class PlantExportPolicy : uint8 {
    // 이름 뒤에 번호를 붙여 새로 만든다.
    Append,
    // 그 에셋을 고친다.
    Replace,
    // 내보내지 않는다.
    Skip
};

} // namespace rocks::plant
