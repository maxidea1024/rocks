#pragma once

#include "AnimationPreviewKind.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationPreviewControl;
class AnimationPreviewPanel;

// 창의 명령 목록에 묶을 것이다.
struct AnimationPreviewCommandListDesc {
    // 재생 명령의 영역과 종류다(DefineAnimationPreviewCommands에 준 것).
    uint64 domain = 0;
    AnimationPreviewKind kind = AnimationPreviewKind::Timeline;
    // "Apply to Asset" 명령의 id다(DefineAnimationPreviewMeshCommand에 준 것). 고른 메시를 바로
    // 에셋에 적는 창(IK Rig)에는 이 명령이 없다. 그때는 비워 둔다.
    Guid applyMesh{};
    WeakPtr<AnimationPreviewPanel> panel{};
    WeakPtr<AnimationPreviewControl> control{};
};

// 미리 보기의 재생, 본 보기, "Apply to Asset"을 묶은 명령 목록이다. 창 전체가 듣는다. 목록은 창보다
// 오래 살 수 있어 미리 보기를 약하게 잡고, set은 함께 쥔다.
//
// 사용 예:
//   auto list = MakeAnimationPreviewCommandList(
//       allocator, set, *editor.bindings,
//       {.domain = MyEditorCommandDomain, .applyMesh = MyApplyCommand, .panel = panel,
//        .control = control});
//
// 오류: set이 null InvalidArgument, 셋에 없는 명령 NotFound, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeAnimationPreviewCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                                const ui::BindingManager& bindings,
                                const AnimationPreviewCommandListDesc& desc) noexcept;

// set을 함께 쥐는 빈 명령 목록이다. CommandList는 셋을 참조로만 쥐므로, 창보다 오래 살 수 있는
// 목록은 이렇게 만든다. 오류: set이 null InvalidArgument, 할당 실패.
Result<SharedPtr<ui::CommandList>>
MakeOwnedCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                     const ui::BindingManager& bindings) noexcept;

} // namespace rocks::editor
