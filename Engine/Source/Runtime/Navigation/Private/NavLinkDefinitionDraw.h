#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Navigation/NavAgentConfig.h>

namespace rocks {

class LineBatcher;
class NavAreaTable;
class World;

} // namespace rocks

namespace rocks::navigation {

// 레벨 에디터에서 고른 Actor의 link 정의를 out에 그린다(Docs/Design/Navigation 10.5절 — UE
// UNavLinkRenderingComponent). navmesh를 지었는지와 상관없이 컴포넌트의 값을 그대로 그린다. 편집
// World가 아니면 그릴 것이 없다. agents는 World가 지원하는 agent다.
//
// 오류: OutOfMemory(그때까지 그린 것은 남는다). 스레드: World의 게임 스레드 전용이다.
Result<void> DrawSelectedLinkDefinitions(World& world, const NavAreaTable& areas,
                                         Span<const NavAgentConfig> agents,
                                         LineBatcher& out) noexcept;

} // namespace rocks::navigation
