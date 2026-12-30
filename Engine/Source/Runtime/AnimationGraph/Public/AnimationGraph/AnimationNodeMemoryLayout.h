#pragma once

#include <Base/Types.h>
#include <Core/Assert.h>

namespace rocks {

// 노드마다의 자료를 메모리 한 덩어리에 놓는 배치다(Docs/Design/AnimationGraph 14.4절). 프로그램을
// 연결할 때 자리를 정한다.
struct AnimationNodeMemoryLayout {
    usize bytes = 0;
    usize alignment = 1;

    // size byte를 끝에 더하고 그 자리를 돌려준다. align은 2의 거듭제곱이다. 노드의 수와 크기에
    // 상한이 있어(AnimationMaxNodes, AnimationNodeRegistry::MaxNodeDataBytes) 넘치지 않는다.
    constexpr usize Add(usize size, usize align) noexcept {
        ROCKS_ASSERT(align != 0 && (align & (align - 1)) == 0);
        const usize offset = (bytes + align - 1) & ~(align - 1);
        bytes = offset + size;
        alignment = align > alignment ? align : alignment;
        return offset;
    }
};

} // namespace rocks
