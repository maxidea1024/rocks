#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks::editor {

// 그래프 화면의 로그 카테고리다(Docs/Design/NodeGraph 11장). 모델이 버린 이력(등록표 변경), 고장,
// 풀지 못한 명령 제목, 놓친 그리기를 남긴다.
inline constexpr LogCategory LogGraphView{"GraphView"};

} // namespace rocks::editor
