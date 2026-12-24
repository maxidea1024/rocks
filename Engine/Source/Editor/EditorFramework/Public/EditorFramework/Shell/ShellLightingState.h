#pragma once

#include <Core/Delegate.h>

namespace rocks::editor {

// 열린 레벨의 구운 조명 상태를 패널에 알린다(Docs/Design/Ignis 14.16.7절). 셸이 구현해
// PanelContext::lighting으로 준다. 레벨 viewport가 "LIGHTING NEEDS TO BE REBUILT"를 보이는 데 쓴다.
// 셸 수명 동안 살고 UI 스레드 전용이다.
//
// 예:
//   if (context.lighting != nullptr && context.lighting->UnbuiltCount() != 0) { ShowMessage(); }
class ShellLightingState {
public:
    virtual ~ShellLightingState() = default;

    // 화면에 알릴, 조명을 다시 구워야 하는 물체의 수다. 알릴 것이 없거나 사용자가 알림을 껐거나
    // Tryout 중이면 0이다.
    virtual usize UnbuiltCount() const noexcept = 0;

    // UnbuiltCount가 바뀐 뒤 부른다. 프레임 갱신 안에서 불리므로 배치를 다시 부탁해도 된다. 더한
    // 쪽이 자기보다 먼저 뗀다.
    virtual MulticastDelegate<void()>& OnUnbuiltCountChanged() noexcept = 0;
};

} // namespace rocks::editor
