#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class AnimationGraphCatalog;

// 전이나 분기점의 조건을 말로 쓴 것이다(Docs/Design/AnimationGraph 25.5절).
struct AnimationConditionText {
    // 예: "Speed > 300", "Grounded and (Speed > 300)", "Never (no condition)", "Automatic". 조건
    // 그래프가 없는 깨진 노드면 비어 있다.
    Text text;
    // 재생이 끝날 때 저절로 하는 전이다. 조건을 보지 않는다.
    bool isAutomatic = false;
    // 조건의 결과에 값을 주는 노드가 있는지다. isAutomatic과 함께 참이면 조건이 무시된다.
    bool isConnected = false;
};

// 전이나 분기점 node의 조건을 말로 써서 out에 담는다. 연산과 함수를 결과에서 두 단계까지 풀고, 더
// 안쪽은 "…"로 줄인다. 읽을 수 없는 값은 "?"다.
//
// 사용 예(툴팁):
//   AnimationConditionText condition;
//   if (DescribeAnimationCondition(view, catalog, transition, allocator, condition)) {
//       lines.Add(condition.text.Clone());
//   }
//
// 오류: 문서에 그런 전이나 분기점이 없음 NotFound, 할당 실패.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
DescribeAnimationCondition(const nodegraph::GraphReadView& view,
                           const AnimationGraphCatalog& catalog, Guid node, Allocator& allocator,
                           AnimationConditionText& out) noexcept;

} // namespace rocks
