#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphPinValue.h>
#include <TextureGraphTools/TexturePinType.h>

// 노드 종류 표의 핀 하나다(Docs/Design/TextureGraph.ko.md 4.2절). 가리키는 글과 배열은 정적 data다.
namespace rocks::texturegraph {

struct TextureNodePin {
    // 저장하는 키다. 문서가 가리키므로 바꾸지 않는다.
    StringView key;
    StringView displayName;
    TexturePinType type = TexturePinType::Image;
    // 잇지 않고 고치지도 않은 입력의 값이다. Image·Color는 선형 RGBA, Float는 r, Vector2는 r·g다.
    LinearColor value{0.0f, 0.0f, 0.0f, 1.0f};
    // Integer와 Enum의 기본값이다.
    int32 integer = 0;
    StringView text{};
    Span<const nodegraph::GraphPinEnumEntry> entries{};
    // Float·Vector2·Integer가 받는 범위다. 둘이 같으면 제한이 없다.
    float minValue = 0.0f;
    float maxValue = 0.0f;

    constexpr bool HasRange() const noexcept {
        return minValue < maxValue;
    }
};

} // namespace rocks::texturegraph
