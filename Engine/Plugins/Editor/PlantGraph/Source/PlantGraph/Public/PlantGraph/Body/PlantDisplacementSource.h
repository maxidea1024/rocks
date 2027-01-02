#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 줄기를 미는 높이가 오는 곳이다(Docs/Design/Foliage 20.3절).
ROCKS_ENUM()
enum class PlantDisplacementSource : uint8 {
    Texture,
    // Mesh Builder에 이은 시트에서, 가지가 쓰는 띠의 Displacement 그림이다.
    BarkSheet
};

} // namespace rocks::plant
