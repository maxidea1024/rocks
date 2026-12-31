#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphMenu.h>

// 메시 공간 가산 블렌드를 바탕에 더하는 두 노드다(Docs/Design/AnimationGraph 27.2절). 끌어 놓기와
// 노드 메뉴의 "Aim Offset"이 함께 쓴다.
namespace rocks {

class AnimationGraphCatalog;

struct AnimationAimOffsetNodes {
    Guid apply{};
    Guid blend{};
};

// query의 자리에 Apply Additive를 놓고(끈 핀에는 이것을 잇는다), 그 왼쪽에 블렌드 재생을 만들어
// 가산 입력에 잇는 명령을 out 끝에 더한다. blendProperties는 블렌드 재생 노드의 속성이다. 비었으면
// 기본 속성이다.
//
// 오류: BuildPlaceNodeCommands와 같다.
Result<AnimationAimOffsetNodes>
BuildAnimationAimOffsetNodes(const nodegraph::GraphMenuQuery& query,
                             const AnimationGraphCatalog& catalog,
                             Span<const uint8> blendProperties, nodegraph::GraphIdSource& ids,
                             Allocator& allocator, nodegraph::GraphCommandList& out) noexcept;

} // namespace rocks
