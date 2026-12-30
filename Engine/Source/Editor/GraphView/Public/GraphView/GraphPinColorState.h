#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 핀별 색(GraphVisualRegistry::SetPinColor)이 쓰이는 연결 상태다(Docs/Design/NodeGraph 11.4.2절
// 개정 38 — UE 머티리얼 Substrate 연산 입력은 연결됐을 때만 accent 색이다).
//
// 사용 예: (void)visuals.SetPinColor(domain, layerType, topKey, accentBlue,
//                                    GraphPinColorState::Connected);
enum class GraphPinColorState : uint8 {
    // 연결 상태와 상관없이 쓴다.
    Always,
    // 간선이 하나 이상 이어졌을 때만 쓴다.
    Connected,
    // 간선이 없을 때만 쓴다.
    Unconnected
};

} // namespace rocks::editor
