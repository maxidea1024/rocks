#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 거울 면에 수직인 축이다(Docs/Design/MeshModeling 7.5절).
ROCKS_ENUM()
enum class EditSkinWeightsAxis : uint8 {
    X,
    Y,
    Z
};

} // namespace rocks::editor
