#pragma once

#include <Localization/Text.h>
#include <NodeGraph/GraphPinValue.h>

namespace rocks::editor {

// 입력 핀 값 편집기의 내용이다(Docs/Design/NodeGraph 11.4.7절 NG5e2 GD-V52 —
// BuildGraphNodeContent가 채운다). info.kind가 None이면 편집기가 없다.
//
// 수명: info의 span(enumEntries·componentNames)과 defaultValue.text는 schema 정적 data라 schema
// 등록 동안 산다. value.text는 늘 비어 있고 Text kind의 보이는 글은 text가 쥔다(읽기 잡기보다 오래
// 산다).
struct GraphNodePinValue {
    nodegraph::GraphPinValueInfo info;
    // 보이는 값이다(저장 값을 읽은 값, 저장 값이 없거나 읽지 못하면 기본값).
    nodegraph::GraphPinValue value;
    Text text;
    // 입력에 저장 값이 있는가(기본값 복원 메뉴 — NG5e2b).
    bool stored = false;
    // 저장 값을 읽지 못했는가(미정 "---"로 보인다 — GD-V51).
    bool corrupt = false;
    // 고칠 수 있는가(ReadOnly 정책·고아 핀·읽기 전용 모델이면 거짓 — 보이되 끈다).
    bool editable = false;
    // 서술·해석 실패 원인이다(None이면 없음 — Describe 실패는 kind None, Decode 실패는
    // CorruptData와 corrupt). 캔버스가 (노드, 핀)마다 Warning 한 번을 남긴다.
    ErrorCode error = ErrorCode::None;
};

} // namespace rocks::editor
