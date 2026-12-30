#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <GraphView/GraphNodeToolTipLine.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 노드에 머물 때 뜨는 툴팁의 내용이다(Docs/Design/NodeGraph 11.4.23절 GD-V174). 도메인의 처리기가
// GraphPinPresenter::DescribeNodeToolTip에서 채운다. 비어 있는 것은 보이지 않는다.
struct GraphNodeToolTip {
    explicit GraphNodeToolTip(Allocator& allocator) noexcept : lines(allocator) {
    }

    // 굵은 첫 줄이다.
    Text title;
    // 제목 아래에 차례대로 보인다.
    Array<GraphNodeToolTipLine> lines;
    // 글 아래에 작은 그림으로 보일 그래프다. 문서에 없으면 그림 없이 뜬다.
    Guid thumbnailGraph;
    // 작은 그림의 오른쪽 아래에 쓴다.
    Text thumbnailLabel;
};

} // namespace rocks::editor
