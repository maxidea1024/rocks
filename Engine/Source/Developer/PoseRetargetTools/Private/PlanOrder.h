#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PoseRetargetTools/ClipRetargetItem.h>

namespace rocks::clip_retarget {

// 계획의 줄을 만들 차례로 놓는다(Docs/Design/PoseRetarget 6.3절). 기준 클립이 그것을 쓰는 클립보다
// 앞에, 컴포지션이 모든 클립의 뒤에 온다. 나머지는 원래 차례다. 만들 수 없는 것을 쓰는 줄과 서로를
// 기준으로 삼는 클립에 issue를 적는다. 따라왔지만(isAdded) 만들 에셋이 쓰지 않는 줄은 뺀다. 만들
// 수 없는 까닭이 있는 줄은 그것 때문에 못 만드는 줄이 있으면 남긴다.
//
// 줄의 원본은 서로 다르고, 줄이 쓰는 클립은 모두 items에 있어야 한다. 오류: OutOfMemory. 실패하면
// items의 차례는 그대로이고 issue는 정하지 않는다.
ROCKS_POSERETARGETTOOLS_API Result<void> OrderPlanItems(Array<ClipRetargetItem>& items,
                                                        Allocator& allocator) noexcept;

} // namespace rocks::clip_retarget
