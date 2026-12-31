#pragma once

#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "../Private/Timeline/AnimationTimelinePreferences.h"
#include "AnimationCompositionEditsTestBench.h"
#include "AnimationEditorShellTestBench.h"

// 컴포지션 편집기 창과 새 컴포지션 시험이 함께 쓰는 장면이다(Docs/Design/AnimationComposition
// 13.14절).
namespace rocks::editor::animation_composition_editor_test_support {

using namespace animation_composition_edits_test_support;
using namespace animation_editor_shell_test_support;

struct CompositionEditorBench : EditorShellBench<CompositionBench, CompositionId> {
    AnimationTimelinePreferences preferences;
    // 열린 창이 모두 나눠 쓰는 뼈대 보기의 설정이다. 설정 파일에 붙지 않았다.
    AnimationSkeletonPreferences skeletons;
};

} // namespace rocks::editor::animation_composition_editor_test_support
