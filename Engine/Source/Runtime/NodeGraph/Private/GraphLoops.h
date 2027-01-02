#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

namespace rocks::nodegraph::detail {

// 화살표로 이은 것들에서 고리 위의 것을 찾는다. i에서 가는 곳은 targets의 [firsts[i], firsts[i +
// 1])이므로 firsts는 수보다 하나 길다. onLoop[i]는 i에서 화살표를 따라 i로 돌아올 수 있는지다. 두
// 고리 사이에 있을 뿐인 것은 거짓이다. 오류: 할당 실패.
Result<void> FindGraphLoops(Span<const uint32> firsts, Span<const uint32> targets,
                            Array<bool>& onLoop) noexcept;

} // namespace rocks::nodegraph::detail
