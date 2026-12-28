#pragma once

#include <Base/Types.h>

// 캔버스 노드의 dirty 표지다(Docs/Design/NodeGraph 5장 GD15 증분 갱신 표,
// GraphCanvas::MarkNodeDirty).
namespace rocks::editor {

// 다시 채운다(핀·속성·기본값·비활성·연결 — 노드 더하기 포함).
inline constexpr uint8 GraphNodeDirtyFill = 1;
// 배치가 바뀌었다(위치만이면 다시 놓기, 고급 펼침·말풍선이면 다시 채움).
inline constexpr uint8 GraphNodeDirtyLayout = 2;

} // namespace rocks::editor
