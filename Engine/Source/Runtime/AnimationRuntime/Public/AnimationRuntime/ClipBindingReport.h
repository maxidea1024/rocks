#pragma once

#include <AnimationRuntime/ClipBindingWarning.h>
#include <Core/Containers/Array.h>

namespace rocks {

// BuildClipBinding의 부수 보고다(Docs/Design/AnimationRuntime 5.1절). 연결을 만드는 쪽이 경고를
// 로그로 남긴다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다.
struct ClipBindingReport {
    explicit ClipBindingReport(Allocator& allocator) noexcept : warnings(allocator) {
    }

    // 발생 순서(원본 이름 → 트랙 순서)다.
    Array<ClipBindingWarning> warnings;
};

} // namespace rocks
