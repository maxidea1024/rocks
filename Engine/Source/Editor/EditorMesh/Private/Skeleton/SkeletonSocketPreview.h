#pragma once

#include <Animation/Skeleton.h>
#include <SkeletonView/SkeletonItemRef.h>

namespace rocks::editor {

// 끄는 동안 화면과 칸이 보이는 소켓 하나의 값이다(Docs/Design/MeshEditor 17.8절 3). 두 에셋은 놓을
// 때까지 그대로다. SkeletonState가 갖는다.
struct SkeletonSocketPreview {
    SkeletonItemRef socket{};
    // 보일 값이다. 이름과 부모 본은 읽지 않는다.
    BoneSocket value{};
    // 복제해서 옮긴다. 원래 소켓도 제자리에 보인다.
    bool duplicate = false;
};

} // namespace rocks::editor
