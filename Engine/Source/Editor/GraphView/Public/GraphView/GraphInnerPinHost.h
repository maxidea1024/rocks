#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <GraphView/GraphNodeInnerPins.h>

namespace rocks::editor {

// 노드 Element가 안쪽 핀의 편집을 보내는 곳이다(캔버스가 비공개로 구현 —
// GraphCanvasInnerPins.cpp). 읽기 전용이면 부르지 않는다.
class GraphInnerPinHost {
public:
    virtual void ConnectInnerPins(Guid node, const GraphInnerLink& link) noexcept = 0;
    virtual void BreakInnerPin(Guid node, const GraphInnerPinRef& pin) noexcept = 0;
    // 받지 않으면 거짓이다.
    virtual bool SetInnerPinValue(Guid node, const GraphInnerPinRef& pin, float value) noexcept = 0;
    // 창 좌표 windowPoint에 pin의 메뉴를 연다.
    virtual void OpenInnerPinMenu(Guid node, const GraphInnerPinRef& pin, Vec2 windowPoint,
                                  uint32 user) noexcept = 0;

protected:
    ~GraphInnerPinHost() noexcept = default;
};

} // namespace rocks::editor
