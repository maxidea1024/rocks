#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class NamePool;

namespace nodegraph {

struct GraphDocument;

} // namespace nodegraph

// 애니메이션 그래프의 슬롯 노드가 쓰는 슬롯이다(ReadAnimationGraphSlots).
struct AnimationGraphSlots {
    explicit AnimationGraphSlots(Allocator& allocator) noexcept : names(allocator) {
    }

    // 노드의 순서다. 같은 이름이 여러 번 있을 수 있다.
    Array<String> names;
    // 속성을 읽을 수 없는 슬롯 노드가 있다. 더 새 버전이거나 깨진 것이다. names에 다 있지 않을 수
    // 있다.
    bool hasUnreadable = false;
};

// 하위 그래프까지 모든 슬롯 노드의 슬롯을 읽는다. 결과에 이어지지 않은 노드의 것도 넣고, 슬롯을
// 고르지 않은 노드는 뺀다. 노드의 카탈로그가 필요 없다. out은 먼저 비운다.
//
// names는 문서의 노드 타입이 든 pool이다. 이름을 새로 만들지 않는다.
// 오류: names의 오류, 할당 실패. 실패하면 out은 비어 있다. 스레드: 어느 스레드든 된다.
//
// 사용 예:
//   AnimationGraphSlots slots(allocator);
//   if (auto read = ReadAnimationGraphSlots(graph.document, names, slots); !read) { return read; }
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
ReadAnimationGraphSlots(const nodegraph::GraphDocument& document, const NamePool& names,
                        AnimationGraphSlots& out) noexcept;

} // namespace rocks
