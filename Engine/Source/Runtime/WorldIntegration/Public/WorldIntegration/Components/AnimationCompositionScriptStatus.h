#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks가 받는 재생 하나의 상태다(Docs/Design/AnimationComposition 6.11절). C++의
// AnimationCompositionStatus에서 스크립트에 보일 수 있는 값만 담고 섹션 이름은 문자열로 바꾼다.
//
// 사용 예(Sparks):
//   if (let status = body.FindAnimationComposition(current)) {
//       if (status.Section == "Loop" && !status.BlendingOut) { ... }
//   }
ROCKS_STRUCT(ScriptType, Name = "AnimationCompositionStatus")
struct AnimationCompositionScriptStatus {
    ROCKS_GENERATED_BODY()

    explicit AnimationCompositionScriptStatus(Allocator& allocator) noexcept : section(allocator) {
    }

    // 로드를 기다린다. 참이면 playRate와 paused만 뜻이 있다.
    ROCKS_PROPERTY(ScriptReadOnly) bool loading = false;
    ROCKS_PROPERTY(ScriptReadOnly) String section;
    // 타임라인 위치(초)다.
    ROCKS_PROPERTY(ScriptReadOnly) float position = 0.0f;
    ROCKS_PROPERTY(ScriptReadOnly) float playRate = 1.0f;
    ROCKS_PROPERTY(ScriptReadOnly) bool paused = false;
    // 이어질 섹션이 없는 끝에 닿아 머물러 있다.
    ROCKS_PROPERTY(ScriptReadOnly) bool reachedEnd = false;
    // 지금의 재생 가중(0–1)이다.
    ROCKS_PROPERTY(ScriptReadOnly) float weight = 0.0f;
    // 스스로 끝나는 중이거나 끊겨서 블렌드 아웃하고 있다.
    ROCKS_PROPERTY(ScriptReadOnly) bool blendingOut = false;
};

} // namespace rocks
