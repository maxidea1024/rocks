#pragma once

#include <SkeletonView/SkeletonItemRef.h>
#include <SkeletonView/SkeletonViewHit.h>

namespace rocks::editor {

// 클릭의 답 하나다. SkeletonViewPicker::Answer가 만들고 SkeletonViewPicker::Apply가 고른다.
struct SkeletonViewPick {
    SkeletonViewHit hit = SkeletonViewHit::Ignored;
    // hit가 Item일 때만 값이 있다.
    SkeletonItemRef item{};
    // 왼쪽 Ctrl 클릭이다. 고른 것에 더하거나 뺀다.
    bool toggles = false;
};

} // namespace rocks::editor
