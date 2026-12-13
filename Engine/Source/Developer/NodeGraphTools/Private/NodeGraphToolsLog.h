#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::nodegraph {

// 노드 그래프 도구의 로그 카테고리다(Docs/Design/NodeGraph 11.4.7절 NG5e). 노드 메뉴가 판정하지
// 못해 뺀 종류, 잇지 못하고 더한 노드를 남긴다.
inline constexpr LogCategory LogNodeGraphTools{"NodeGraphTools"};

} // namespace rocks::nodegraph
