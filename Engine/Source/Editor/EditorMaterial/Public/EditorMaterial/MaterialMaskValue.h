#pragma once

#include <Meta/Annotations.h>

namespace rocks::editor {

// Static Component Mask 파라미터의 값이다(Docs/Design/MaterialEditor 15.5절). 한 칸에 체크 넷으로
// 보이려고 묶었다(UE FDComponentMaskParameter).
ROCKS_STRUCT()
struct MaterialMaskValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Mask") bool r = false;
    ROCKS_PROPERTY(Edit, Category = "Mask") bool g = false;
    ROCKS_PROPERTY(Edit, Category = "Mask") bool b = false;
    ROCKS_PROPERTY(Edit, Category = "Mask") bool a = false;
};

} // namespace rocks::editor
