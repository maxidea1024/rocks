#pragma once

#include <Core/Delegate.h>

namespace rocks::editor {

// 열린 레벨의 navmesh 상태를 패널에 알린다(Docs/Design/Navigation 15.7절). 셸이 구현해
// PanelContext::navigation으로 준다. 레벨 viewport가 "NAVMESH NEEDS TO BE REBUILT"를 보이는 데
// 쓴다. 셸 수명 동안 살고 UI 스레드 전용이다.
//
// 예:
//   if (context.navigation != nullptr && context.navigation->NeedsRebuild()) { ShowMessage(); }
class ShellNavigationState {
public:
    virtual ~ShellNavigationState() = default;

    // 화면에 navmesh를 다시 지으라고 알려야 하는지다. 자동 갱신이 곧 맞출 것이거나, Build Paths가
    // 도는 중이거나, 사용자가 알림을 껐거나, Tryout 중이면 거짓이다.
    virtual bool NeedsRebuild() const noexcept = 0;

    // NeedsRebuild가 바뀐 뒤 부른다. 프레임 갱신 안에서 불리므로 배치를 다시 부탁해도 된다. 더한
    // 쪽이 자기보다 먼저 뗀다.
    virtual MulticastDelegate<void()>& OnNeedsRebuildChanged() noexcept = 0;
};

} // namespace rocks::editor
