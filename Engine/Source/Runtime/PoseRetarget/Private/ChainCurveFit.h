#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks::retarget_detail {

// 사슬의 뼈마다 끝이 line을 이은 꺾은선 위에 오게 돌린다(Docs/Design/PoseRetarget 3.4절 — UE
// FChainDecoderFK::MatchChain). bones는 시작 본에서 끝 본까지의 component 변환이고 시작 본의 자리는
// 그대로다. line의 첫 점은 시작 본의 자리여야 하고, 점은 둘 이상이어야 한다. line이 한 점이면
// 아무것도 하지 않는다.
void FitChainToLine(Span<const Vec3d> line, Span<Transform3d> bones) noexcept;

} // namespace rocks::retarget_detail
