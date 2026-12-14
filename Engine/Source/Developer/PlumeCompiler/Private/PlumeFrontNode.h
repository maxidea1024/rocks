#pragma once

#include "PlumeFrontNodeState.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 노드 하나의 번역 상태다. 핀 목록은 노드마다 따로 가진다(다른 노드 핀을 모아도 앞서 돌려준 Span이
// 그대로다).
struct FrontNode {
    explicit FrontNode(Allocator& allocator) noexcept : pins(allocator) {
    }

    FrontNodeState state = FrontNodeState::Unvisited;
    // outputs_ 자리.
    uint32 firstOutput = 0;
    uint32 outputCount = 0;
    bool pinsCollected = false;
    Array<nodegraph::PinDescriptor> pins;
};

} // namespace rocks::plume_compiler_detail
