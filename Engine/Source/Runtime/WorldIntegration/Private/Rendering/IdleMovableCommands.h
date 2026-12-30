#pragma once

#include <Core/Result.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 움직이지 않는 Movable 메시의 이름을 적는 콘솔 명령이다(Docs/Design/Renderer 43.5h절).
// 렌더러는 인스턴스 번호만 알므로 게임 lane이 컴포넌트를 찾아 적는다. Release에는 없다.
namespace rocks::detail {

// render.shadow.list_idle_movables를 등록한다. 오류: ConfigContext::Register의 오류.
Result<void> RegisterIdleMovableCommands(config::ConfigContext& context) noexcept;

// 명령이 target의 장면을 다루게 한다. world에 설정 문맥이 없거나 미리보기 World면 아무 일도 없다.
// 게임 lane 전용이다.
void BindIdleMovableCommands(const World& world, RenderSceneCommandTarget& target) noexcept;

// target을 뗀다. 같은 콘솔에 앞서 묶은 장면이 남았으면 그 장면이 다시 받는다. 묶지 않았으면 아무
// 일도 없다.
void UnbindIdleMovableCommands(RenderSceneCommandTarget& target) noexcept;

} // namespace rocks::detail
