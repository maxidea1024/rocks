#pragma once

#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavQueryResult.h>

namespace rocks {

// 경로 찾기 결과다(Docs/Design/Navigation 3.2절 — UE FPathFindingResult). result가 Success일 때만
// path가 뜻을 가진다. 만드는 쪽은 질의 구현이다(NavPath 할당기 규칙).
struct ROCKS_WORLD_API NavPathResult {
    explicit NavPathResult(Allocator& allocator) noexcept;

    NavQueryResult result = NavQueryResult::Invalid;
    NavPath path;
    // 끝점에 닿지 못한 부분 경로다(path.partial과 같다).
    bool partial = false;
    // node pool이 모자라 검색을 끝까지 하지 못했다(maxSearchNodes — 경로는 그때까지 가장 가까운
    // 곳).
    bool outOfNodes = false;
    // Detour가 경로 버퍼가 모자라다고 알렸다(통로·점 버퍼는 넘치지 않게 잡으므로 방어 표지다).
    bool truncated = false;
    // 시작점을 질의 범위 안 navmesh에 투영하지 못했다(result는 Error, 그 tile이 미상주면 Fail).
    bool startNotNavigable = false;
    // 내려간 레벨 navigation tile(미상주 — Docs/Design/Navigation 5.7절)에 막혔다: 시작점·끝점이
    // 미상주 tile에 있거나, 부분 경로 검색이 미상주 tile로 이어지는 바깥 변에 닿았다. 그 레벨을
    // 다시 올리면 경로가 생길 수 있다(목표 방향은 보지 않으므로 거짓 양성이 있을 수 있다).
    bool needsStreaming = false;
};

} // namespace rocks
