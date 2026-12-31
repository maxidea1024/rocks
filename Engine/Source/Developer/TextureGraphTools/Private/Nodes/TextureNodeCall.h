#pragma once

#include "TextureRowRunner.h"

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphPinValue.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureNodeType.h>

// 노드 하나의 계산 입력이다(Docs/Design/TextureGraph.ko.md 6.1절). 색인은
// 표(TextureNodeType::inputs)의 입력 핀 순서다.
namespace rocks::texturegraph {

struct TextureNodeCall {
    TextureNodeOp op = TextureNodeOp::Output;
    // 결과 그림의 크기다.
    uint32 width = 1;
    uint32 height = 1;
    // Image 핀의 그림이다. 크기는 결과와 같거나 1x1이다. 다른 형식의 핀은 null이다.
    const TextureImage* images[MaxTextureNodeInputs] = {};
    // 다른 형식의 핀 값이다.
    nodegraph::GraphPinValue values[MaxTextureNodeInputs];
    // Texture 노드의 원본 그림이다. 고르지 않았으면 null이다.
    const TextureImage* texture = nullptr;
    const TextureRowRunner* rows = nullptr;
    Allocator* allocator = nullptr;

    float Float(usize pin) const noexcept {
        return static_cast<float>(values[pin].components[0]);
    }

    Vec2 Vector(usize pin) const noexcept {
        return Vec2(static_cast<float>(values[pin].components[0]),
                    static_cast<float>(values[pin].components[1]));
    }

    LinearColor Color(usize pin) const noexcept {
        const double* components = values[pin].components;
        return LinearColor(static_cast<float>(components[0]), static_cast<float>(components[1]),
                           static_cast<float>(components[2]), static_cast<float>(components[3]));
    }

    // 1 이상인 개수 값이다. 문서의 값이 범위를 벗어났어도 1 이상이다.
    uint32 Count(usize pin) const noexcept {
        constexpr int64 MaxCount = 65535;
        const int64 value = values[pin].integer;
        return static_cast<uint32>(value < 1 ? 1 : value > MaxCount ? MaxCount : value);
    }

    template <typename E>
    E Choice(usize pin) const noexcept {
        return static_cast<E>(values[pin].enumValue);
    }
};

// 결과 그림들이다. 표(TextureNodeType::outputs)의 순서다.
using TextureNodeResults = TextureImage (&)[MaxTextureNodeOutputs];

} // namespace rocks::texturegraph
