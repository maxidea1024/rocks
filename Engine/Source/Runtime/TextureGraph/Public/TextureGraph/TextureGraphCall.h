#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <TextureGraph/TexturePinValue.h>

// 다른 그래프를 부르는 노드의 속성이다(Docs/Design/TextureGraph.ko.md 5.7절). 부를 에셋은 노드의
// Graph 핀 값에 있고, 여기에는 그 그래프의 핀 사본만 둔다. 그래서 부르는 에셋을 열지 않아도 노드의
// 핀을 알 수 있다. 편집기가 에셋을 고를 때와 그 에셋이 바뀐 때 사본을 다시 쓴다.
namespace rocks::texturegraph {

// 부르는 그래프의 입력이나 출력 하나다.
ROCKS_STRUCT()
struct TextureGraphCallPin {
    ROCKS_GENERATED_BODY()

    explicit TextureGraphCallPin(Allocator& allocator) noexcept
        : name(allocator), defaultValue(allocator) {
    }

    ROCKS_PROPERTY() String name;
    // texturegraph::TexturePinType 값이다.
    ROCKS_PROPERTY() int32 type = 0;
    // 입력 노드의 기본값이다. 부르는 쪽이 비워 둔 핀에 보인다.
    ROCKS_PROPERTY() TexturePinValue defaultValue;
};

ROCKS_STRUCT()
struct TextureGraphCallProperties {
    ROCKS_GENERATED_BODY()

    explicit TextureGraphCallProperties(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator) {
    }

    ROCKS_PROPERTY() Array<TextureGraphCallPin> inputs;
    ROCKS_PROPERTY() Array<TextureGraphCallPin> outputs;
};

} // namespace rocks::texturegraph
