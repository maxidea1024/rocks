#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 글꼴 파라미터의 값이다(Docs/Design/MaterialSystem 6.15절 7항). 한 줄 아래에 글꼴과 페이지를 두
// 자식 줄로 보이려고 묶었다(UE UDEditorFontParameterValue).
ROCKS_STRUCT()
struct MaterialFontValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Font Value")
    material::MaterialAssetReference font;
    ROCKS_PROPERTY(Edit, Category = "Font", DisplayName = "Font Page") int32 page = 0;
};

} // namespace rocks::editor
