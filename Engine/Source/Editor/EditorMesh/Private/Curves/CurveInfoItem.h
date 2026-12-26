#pragma once

#include <Animation/Skeleton.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 목록에 보이는 커브 하나다. 에셋의 값을 복사한 것이다.
struct CurveInfoItem {
    explicit CurveInfoItem(Allocator& allocator) noexcept : info(allocator), text(allocator) {
    }

    SkeletonCurveInfo info;
    // info.name의 글이다.
    String text;
};

} // namespace rocks::editor
