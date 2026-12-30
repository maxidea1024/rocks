#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class DockManager;
class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewPanel;
class EditorViewportModuleApi;
class PreviewSceneTab;
struct AssetEditorArgs;

// 애니메이션 에셋 창의 Preview Scene Settings 탭을 만들어 area에 등록한다. 자리는 부르는 쪽이
// 정한다. viewports가 null이면 탭이 없고 빈 참조로 성공한다(까닭은 모듈이 등록할 때 로그로 남긴다).
// 돌려준 탭은 panel보다 먼저 Release한다.
//
// 사용 예(창의 독 짓기):
//   auto scene = AddAnimationPreviewSceneTab(allocator, area, MyPreviewSceneTab, editor, viewports,
//                                            panel);
//   if (scene && scene.Value()) {
//       (void)area.Dock(MyPreviewSceneTab, MyDetailsTab, ui::DockSide::Center);
//       ConnectPreviewSceneTab(*panel->Preview()->Viewport(), docks, MyPreviewSceneTab);
//   }
// wrap은 설정의 요소를 받아 탭의 내용을 돌려준다(PreviewSceneTab::StartArgs::wrap). 비어 있으면
// 설정만 보인다.
//
// 오류: panel이 null이거나 놓였음 InvalidArgument, 탭 만들기와 등록의 오류.
Result<SharedPtr<PreviewSceneTab>> AddAnimationPreviewSceneTab(
    Allocator& allocator, ui::DockManager& area, StringView tab, const AssetEditorArgs& editor,
    EditorViewportModuleApi* viewports, const SharedPtr<AnimationPreviewPanel>& panel,
    Delegate<Result<SharedPtr<ui::Element>>(const SharedPtr<ui::Element>&)>&& wrap = {}) noexcept;

} // namespace rocks::editor
