#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <RenderData/ViewDesc.h>

namespace rocks::editor {

// 구운 조명을 보는 보기 모드의 자료를 셸이 만들게 한다(Docs/Design/Ignis 14.19.7절). 셸이 구현해
// PanelContext::lightingViews로 준다. 레벨 viewport는 자기가 쓰는 모드만 알리고, 셸은 그 모드를
// 쓰는 viewport가 있을 때만 자료를 만들어 편집 World에 넘긴다. 셸 수명 동안 살고 UI 스레드
// 전용이다.
//
// 예(viewport 패널):
//   (void)views.SetViewMode(this, viewport.ViewMode());   // 시작할 때와 바뀔 때
//   ...
//   views.RemoveViewport(this);                           // 사라질 때
class ShellLightingViews {
public:
    virtual ~ShellLightingViews() = default;

    // viewport가 지금 쓰는 보기 모드다. viewport는 구별에만 쓰는 값이다. 오류: 할당 실패(그
    // viewport는 세지 않는다).
    virtual Result<void> SetViewMode(const void* viewport,
                                     render::RenderViewMode mode) noexcept = 0;
    // 알린 적이 없는 viewport면 아무 일도 하지 않는다.
    virtual void RemoveViewport(const void* viewport) noexcept = 0;

    // Lightmap Texel State를 보는데 texel 상태 파일을 읽지 못한 Level이 있는가다. 그 Level의 물체는
    // "모름"으로 보인다.
    virtual bool IsMissingTexelStates() const noexcept = 0;
    // IsMissingTexelStates가 바뀐 뒤 부른다. 프레임 갱신 안에서 불리므로 배치를 다시 부탁해도
    // 된다. 더한 쪽이 자기보다 먼저 뗀다.
    virtual MulticastDelegate<void()>& OnTexelStatesChanged() noexcept = 0;
};

} // namespace rocks::editor
