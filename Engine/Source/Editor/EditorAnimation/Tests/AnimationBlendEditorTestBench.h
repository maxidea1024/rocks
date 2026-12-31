#pragma once

#include "../Private/Blend/AnimationBlendWindow.h"
#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "AnimationBlendEditsTestBench.h"
#include "AnimationEditorShellTestBench.h"

#include <EditorAnimation/AnimationBlendEditorIds.h>

// 블렌드 편집기 창과 새 블렌드 시험이 함께 쓰는 장면이다(Docs/Design/AnimationBlend 10.2절).
namespace rocks::editor::animation_blend_editor_test_support {

using namespace animation_blend_edits_test_support;
using namespace animation_editor_shell_test_support;

struct BlendEditorBench : EditorShellBench<EditsBench, BlendId> {
    // 열린 창이 모두 나눠 쓰는 뼈대 보기의 설정이다. 설정 파일에 붙지 않았다.
    AnimationSkeletonPreferences skeletons;
};

} // namespace rocks::editor::animation_blend_editor_test_support
