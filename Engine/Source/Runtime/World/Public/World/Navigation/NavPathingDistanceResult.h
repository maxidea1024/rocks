#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <World/Navigation/NavPathingDistanceNode.h>

namespace rocks {

// 경로 거리 검색 결과다(Docs/Design/Navigation 3.7절 ND54 — UE GetPolysWithinPathingDistance의 node
// pool). NavigationSystem::SearchPathingDistance가 채운다. node는 검색이 얻은 차례다(닿았으나
// 펼치지 않은 node 포함 — UE HasPath가 pool 전체를 본다).
//
// 사용 예:
//   NavPathingDistanceResult reach(allocator);
//   if (navigation->SearchPathingDistance(origin, 1500.0, reach, agent)) {
//       if (const NavPathingDistanceNode* node = reach.Find(point.polyRef)) { ... }
//   }
//
// 수명: 쓰는 쪽 할당기로 배열을 잡는다. 스레드: 게임 스레드.
class ROCKS_WORLD_API NavPathingDistanceResult {
public:
    explicit NavPathingDistanceResult(Allocator& allocator) noexcept
        : nodes_(allocator), sorted_(allocator) {
    }

    // 검색 차례의 node다.
    Span<const NavPathingDistanceNode> Nodes() const noexcept {
        return nodes_.View();
    }

    // poly의 node다(없으면 null — 무효 ref도 null).
    const NavPathingDistanceNode* Find(NavPolyRef poly) const noexcept;

    // node pool이 모자라 닿은 다각형을 다 담지 못했다.
    bool OutOfNodes() const noexcept {
        return outOfNodes_;
    }

    // 비운다(검색이 처음에 부른다).
    void Reset() noexcept;

    // node를 차례로 더한다(검색 구현이 부른다 — 끝나면 Finish). 오류: OutOfMemory.
    Result<void> Add(const NavPathingDistanceNode& node) noexcept;

    // 찾기 색인을 만들고 표지를 둔다. 오류: OutOfMemory(결과는 빈다).
    Result<void> Finish(bool outOfNodes) noexcept;

private:
    Array<NavPathingDistanceNode> nodes_;
    // nodes_ 번호를 poly 오름차순으로 둔 색인이다.
    Array<uint32> sorted_;
    bool outOfNodes_ = false;
};

} // namespace rocks
