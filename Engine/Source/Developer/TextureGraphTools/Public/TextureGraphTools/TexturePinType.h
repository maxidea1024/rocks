#pragma once

#include <Base/Types.h>

// 텍스처 그래프의 핀 형식이다(Docs/Design/TextureGraph.ko.md 4.1절).
namespace rocks::texturegraph {

// 값은 도메인 핀 타입 표의 색인(nodegraph::PinTypeId)이다.
enum class TexturePinType : uint8 {
    // 선형 RGBA 그림이다. 잇지 않은 입력은 색 하나로 채운 그림이고, Float와 Color 출력도 받는다.
    Image,
    Float,
    Color,
    Vector2,
    // 아래 형식은 출력 핀이 없다. 노드의 설정이다.
    Integer,
    Enum,
    Text,
    // Texture2D 에셋이다.
    Texture,
    // Output Settings 노드가 Output 노드에 주는 설정이다. 값 칸이 없고 잇기만 한다.
    Settings,
    // TextureGraph 에셋이다.
    Graph,
    // Material이나 MaterialInstance 에셋이다.
    Material,
    // MaterialFunction 에셋이다.
    MaterialFunction
};

inline constexpr uint32 TexturePinTypeCount = 12;

} // namespace rocks::texturegraph
