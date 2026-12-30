#pragma once

#include <Meta/Annotations.h>

namespace rocks::inspector_gallery {

// 갤러리 enum이다(Docs/Design/RocksStrata 29장 ST6e2): 표시 이름 있는 열거자와 콤보에 없는 숨긴
// 열거자.
ROCKS_ENUM()
enum class InspectorGalleryMode : uint8 {
    Idle = 0,
    Run ROCKS_ENUMERATOR(DisplayName = "Running") = 1,
    Secret ROCKS_ENUMERATOR(Hidden) = 2,
};

} // namespace rocks::inspector_gallery
