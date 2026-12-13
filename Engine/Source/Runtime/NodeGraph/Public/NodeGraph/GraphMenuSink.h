#pragma once

#include <Core/Result.h>
#include <NodeGraph/GraphMenu.h>

namespace rocks::nodegraph {

// 도메인 메뉴 항목을 받는다(CollectMenuActions가 채운다).
class GraphMenuSink {
public:
    virtual ~GraphMenuSink() noexcept = default;

    // 항목 하나를 더한다. displayName이 비면 InvalidArgument다(항목을 더하지 않는다). 할당 실패는
    // 그 오류다.
    virtual Result<void> Add(const GraphMenuAction& action) noexcept = 0;
};

} // namespace rocks::nodegraph
