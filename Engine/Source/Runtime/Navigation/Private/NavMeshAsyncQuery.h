#pragma once

// 비동기 작업 질의 문맥 접점이다(Docs/Design/Navigation 6.5절 NV6c). 모듈 안과 시험 전용이다(Detour
// 헤더를 넣지 않는다).
#include <Navigation/NavMesh.h>

namespace rocks::navigation {

// navMesh에 비동기 작업 질의 문맥이 없으면 만든다. 게임 스레드에서, 그 navmesh로 도는 작업이 없을
// 때 부른다. 빈 navmesh와 이미 있는 문맥은 true다(빈 navmesh 질의는 Error다). 할당 실패는 false다.
ROCKS_NAVIGATION_API bool EnsureAsyncQueryContext(NavMesh& navMesh) noexcept;

// 비동기 작업 문맥으로 경로를 찾는다(작업 스레드). 인자 검사·결과는 NavMesh::FindPath와 같다.
// 문맥이 없으면 Error다(Warning). 같은 navmesh의 게임 스레드 질의와 동시에 불러도 된다(Detour
// navmesh 읽기만 같이 한다). navmesh를 바꾸는 함수와는 동시에 부르지 않는다(6.5절 멈춤·기다림).
ROCKS_NAVIGATION_API NavPathResult FindPathAsyncContext(NavMesh& navMesh,
                                                        const NavPathQuery& query) noexcept;

} // namespace rocks::navigation
