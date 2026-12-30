#pragma once

#include "../Private/Blend/AnimationBlendWindow.h"
#include "AnimationBlendEditsTestBench.h"
#include "AnimationEditorShellTestBench.h"

#include <EditorAnimation/AnimationBlendEditorIds.h>

// 블렌드 편집기 창과 새 블렌드 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.2절).
namespace rocks::editor::animation_blend_editor_test_support {

using namespace animation_blend_edits_test_support;
using namespace animation_editor_shell_test_support;

struct BlendEditorBench : EditorShellBench<EditsBench, BlendId> {};

} // namespace rocks::editor::animation_blend_editor_test_support
