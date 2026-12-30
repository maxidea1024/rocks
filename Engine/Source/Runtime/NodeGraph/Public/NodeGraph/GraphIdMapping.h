#pragma once

#include <Base/Guid.h>

namespace rocks::nodegraph {

// 옮긴 노드·그래프·주석의 옛 id → 새 id다(붙여넣기 — Docs/Design/NodeGraph 9.4절).
struct GraphIdMapping {
    Guid from;
    Guid to;
};

} // namespace rocks::nodegraph
