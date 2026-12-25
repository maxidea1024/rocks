#pragma once

#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

// 모양을 물을 핀이다. 참조는 호출 동안만 쓴다.
struct GraphPinPresentationQuery {
    const nodegraph::GraphNode& node;
    const nodegraph::PinDescriptor& pin;
};

// 핀 하나를 보이는 모양이다(GraphPinPresenter::Present가 고친다 — 기본값은 보통 모양).
struct GraphPinPresentation {
    // 핀 줄을 두지 않는다. 연결은 문서에 남고 그 선은 그리지 않는다.
    bool hidden = false;
    // 지금 쓰이지 않는 핀이다: 그림·이름·연결선을 흐리게 칠하고 값 편집기를 두지 않는다.
    bool inactive = false;
    // 서술 이름 대신 쓸 이름이다(빈 Text면 서술 이름).
    Text name{};
    // 이름 글을 보이지 않는다(핀 그림만). 참이면 name을 보지 않고, 서술 이름이 없는 데이터 핀도 키
    // 원문을 보이지 않는다.
    bool unnamed = false;
    // 핀 위에 머물 때의 글이다(빈 Text면 없음 — GraphCanvas::SetPinToolTipSource의 글이 앞선다).
    Text toolTip{};
};

} // namespace rocks::editor
