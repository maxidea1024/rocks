#pragma once

#include <Base/Types.h>

namespace rocks {

// BuildClipBinding이 대체하거나 건너뛴 항목의 종류다(Docs/Design/AnimationRuntime 5.1절).
enum class ClipBindingWarningKind : uint8 {
    // 클립의 리타깃 원본 이름이 스켈레톤 retargetSources에 없어 스켈레톤 기준 pose를 썼다.
    // index는 0이다.
    RetargetSourceMissing = 0,
    // 리타깃 원본 pose가 짧아 그 본의 리타깃을 건너뛰었다. index = 스켈레톤 본 번호.
    RetargetPoseMissingBone = 1
};

// 경고 하나다.
struct ClipBindingWarning {
    ClipBindingWarningKind kind = ClipBindingWarningKind::RetargetSourceMissing;
    uint32 index = 0;
};

// 경고 종류의 영어 이름이다(로그용 — 예: "RetargetSourceMissing").
ROCKS_ANIMATIONRUNTIME_API const char* ClipBindingWarningName(ClipBindingWarningKind kind) noexcept;

} // namespace rocks
