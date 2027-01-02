#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

// 부르는 노드(`Texture.Graph`)를 편 자리의 표다(Docs/Design/TextureGraph.ko.md 6.1절). 부르는
// 노드는 부른 그래프의 노드들로 바뀌므로, 그 노드의 출력과 문제를 옮길 때 쓴다.
namespace rocks::texturegraph {

// 계산할 노드의 출력 하나다.
struct TextureGraphCallTarget {
    Guid node{};
    usize output = 0;
};

class TextureGraphCallMap {
public:
    // 부르는 노드의 출력 하나와 그것을 만드는 노드다. 출력의 순서는 핀 순서다.
    struct Output {
        Guid call{};
        Guid node{};
    };

    // 편 노드와 문서에 있는 부르는 노드다.
    struct Owner {
        Guid node{};
        Guid call{};
    };

    explicit TextureGraphCallMap(Allocator& allocator) noexcept
        : outputs(allocator), owners(allocator) {
    }

    void Clear() noexcept {
        outputs.Clear();
        owners.Clear();
    }

    // node의 output을 만드는 노드다. 부르는 노드가 아니면 그대로다.
    TextureGraphCallTarget Resolve(Guid node, usize output) const noexcept {
        usize at = 0;
        for (const Output& each : outputs) {
            if (each.call == node && at++ == output) {
                return {each.node, 0};
            }
        }

        return {node, output};
    }

    // 부르는 노드 node의 출력 수다. 부르는 노드가 아니면 0이다.
    usize OutputCount(Guid node) const noexcept {
        usize count = 0;
        for (const Output& each : outputs) {
            count += each.call == node ? 1 : 0;
        }

        return count;
    }

    // 편 노드면 문서에 있는 부르는 노드이고, 아니면 그대로다.
    Guid OwnerOf(Guid node) const noexcept {
        for (const Owner& each : owners) {
            if (each.node == node) {
                return each.call;
            }
        }

        return node;
    }

    Array<Output> outputs;
    Array<Owner> owners;
};

} // namespace rocks::texturegraph
