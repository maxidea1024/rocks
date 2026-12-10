#pragma once

namespace rocks::navigation {

// Recast·Detour 프로세스 hook을 건다(Docs/Design/Navigation 2.3절): 할당·해제는 Core
// LibraryHeap(프로세스 수명 할당기 — upstream 해제 함수가 크기를 받지 않으므로 블록 앞 크기 머리를
// 그 힙이 둔다), assert 실패는 Rocks assert처럼 Fatal(NDEBUG 구성은 upstream assert가 컴파일되지
// 않는다). hook은 전역이라 처음 부를 때 한 번만 건다(스레드 안전). navmesh를 짓거나 Detour 객체를
// 만들기 전에 부른다.
void EnsureRecastRuntime() noexcept;

} // namespace rocks::navigation
