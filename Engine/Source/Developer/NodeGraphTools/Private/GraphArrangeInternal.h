#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <NodeGraphTools/GraphArrange.h>

// GraphArrange·GraphAutoLayout이 함께 쓰는 입력 검사와 색인이다(모듈 안 전용).
namespace rocks::nodegraph::arrange_detail {

// 노드 id → 입력 위치 색인과 id 정렬 순번이다.
struct ArrangeIndex {
    explicit ArrangeIndex(Allocator& allocator) noexcept : slots(allocator), idRank(allocator) {
    }

    HashMap<Guid, usize> slots;
    // 입력 위치 i 노드의 id 정렬 순번이다(GuidLess 오름차순 0부터 — 결정적 tie-break 키).
    Array<usize> idRank;
};

// 노드 목록을 검사하고 색인을 만든다. 오류: 같은 id 둘·비유한 위치·비유한이거나 음수인 크기는
// InvalidArgument, 할당 실패는 OutOfMemory다.
Result<void> BuildArrangeIndex(Span<const ArrangeNode> nodes, Allocator& allocator,
                               ArrangeIndex& index) noexcept;

// 연결 끝을 입력 위치로 바꾼다(한 노드 안 연결은 건너뛴다). 오류: 끝이 색인에 없거나 핀 높이가
// 비유한이면 InvalidArgument, 할당 실패는 OutOfMemory다.
struct ArrangeLinkSlots {
    usize from = 0;
    float fromPinY = 0.0f;
    usize to = 0;
    float toPinY = 0.0f;
};

Result<void> ResolveArrangeLinks(Span<const ArrangeLink> links, const ArrangeIndex& index,
                                 Array<ArrangeLinkSlots>& out) noexcept;

} // namespace rocks::nodegraph::arrange_detail
