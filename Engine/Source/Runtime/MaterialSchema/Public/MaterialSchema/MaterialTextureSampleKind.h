#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::material {

// 머티리얼의 텍스처 slot이 화면에 필요한 mip을 아는지다(Docs/Design/TextureStreaming 5.7.6절).
ROCKS_ENUM()
enum class MaterialTextureSampleKind : uint8 {
    // 내용을 읽지 않는다(크기만 읽거나, 상주를 따로 관리하는 sparse volume texture나 런타임 가상
    // 텍스처다).
    NotSampled = 0,
    // 읽지만 좌표나 mip을 식으로 구하지 못했다. 모든 mip이 필요하다.
    Unmeasured = 1,
    // 좌표가 메시 UV를 따라 변하는 빠르기를 안다.
    Measured = 2
};

} // namespace rocks::material
