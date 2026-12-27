#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::detail {

// 다른 선의 끝점이 선의 중간에 닿으면 그 자리에서 선을 나눈다(Docs/Design/DynamicMesh 3.5절 2단계).
// 벽에 닿은 구멍이 매듭을 얻어 바깥 윤곽과 한 줄로 이어진다. 정점이 선의 중간에 놓인 메시(T자
// 이음매)도 닫힌다.
//
// endpoints는 선마다 둘이고 유한해야 한다. pieces에는 나눈 선마다 두 끝의 endpoints 번호를
// 채운다(앞 내용은 지운다). 방향은 원래 선과 같다. 오류: 할당 실패 OutOfMemory.
Result<void> SplitAtContacts(Span<const Vec2d> endpoints, Array<uint32>& pieces) noexcept;

} // namespace rocks::detail
