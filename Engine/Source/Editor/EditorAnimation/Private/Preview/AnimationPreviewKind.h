#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 미리 보기의 재생에 자리가 있는지다(Docs/Design/AnimationBlend 10.11.2절). 재생 명령, 재생 줄의
// 단추, Show 메뉴가 이것으로 갈린다.
enum class AnimationPreviewKind : uint8 {
    // 자리가 없다(애니메이션 그래프). 다시 시작이 있다.
    Live,
    // 처음과 끝이 있다(블렌드, 컴포지션). AnimationPreviewControl::Timeline이 null이 아니다.
    Timeline
};

} // namespace rocks::editor
