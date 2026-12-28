#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraphTools/GraphText.h>

// 조각 안의 노드와 하위 그래프를 찾는 표다(Docs/Design/NodeGraph 10.2절). 조각 읽기와 붙여넣기가
// 함께 쓴다.
namespace rocks::nodegraph {

// 조각이 쓸 수 없는 모양인 까닭이다.
enum class FragmentFault : uint8 {
    None,
    // 노드, 그래프, 주석 가운데 같은 종류의 id가 겹친다.
    DuplicateId,
    // 주인을 따라 올라가도 고른 노드에 닿지 않는 하위 그래프가 있다.
    UnreachableGraph
};

// fault의 진단 문구다(영어).
StringView FragmentFaultMessage(FragmentFault fault) noexcept;

// 조각의 그래프 번호다. 0은 고른 노드가 있는 조각 자신이고, n은 fragment.graphs[n - 1]이다.
inline constexpr uint32 FragmentRoot = 0;

struct FragmentNodeSpot {
    Guid id;
    uint32 graph = FragmentRoot;
    uint32 node = 0;
};

// 조각은 표보다 오래 살아야 하고 그동안 바뀌지 않아야 한다.
class FragmentIndex {
public:
    explicit FragmentIndex(Allocator& allocator) noexcept
        : spots_(allocator), owners_(allocator), order_(allocator) {
    }

    // 표를 만든다. 조각의 모양이 틀리면 성공을 돌려주고 Fault에 까닭을 둔다(그때 나머지 함수는 쓰지
    // 않는다). 실패는 할당 오류다.
    Result<void> Build(const GraphFragment& fragment) noexcept;

    FragmentFault Fault() const noexcept {
        return fault_;
    }

    // id인 노드의 자리다. 없으면 nullptr이다.
    const FragmentNodeSpot* Find(Guid id) const noexcept;

    // graph(1 이상)의 주인 노드 자리다.
    const FragmentNodeSpot& OwnerOf(uint32 graph) const noexcept {
        return spots_[owners_[graph]];
    }

    // 하위 그래프 번호를 주인이 앞에 오는 순서로 늘어놓은 것이다(FragmentRoot는 없다).
    Span<const uint32> ParentsFirst() const noexcept {
        return order_.View();
    }

private:
    FragmentFault fault_ = FragmentFault::None;
    // 노드 id 순이다.
    Array<FragmentNodeSpot> spots_;
    // 그래프 번호마다 주인 노드의 spots_ 위치다.
    Array<usize> owners_;
    Array<uint32> order_;
};

} // namespace rocks::nodegraph
