#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 노드 본문을 놓는 자리다(Docs/Design/NodeGraph 11.4.17절 GD-V143 — UE
// SGraphNodeMaterialBase::CreateBelowPinControls).
enum class GraphNodeBodySide : uint8 {
    // 입력 열 아래, 왼쪽에 맞춘다.
    Left,
    // 출력 열 아래, 오른쪽에 맞춘다.
    Right,
    // 두 열 아래 가운데다(UE는 왼쪽 — 노드가 본문보다 넓을 때 한쪽만 비어 보여 바꾼다).
    Below
};

// 보이는 핀 줄 수로 자리를 고른다. 줄이 적은 쪽이고, 출력이 없으면 왼쪽, 같으면 두 열 아래다.
constexpr GraphNodeBodySide ChooseGraphNodeBodySide(usize inputs, usize outputs) noexcept {
    if (inputs < outputs || outputs == 0) {
        return GraphNodeBodySide::Left;
    }

    return inputs > outputs ? GraphNodeBodySide::Right : GraphNodeBodySide::Below;
}

} // namespace rocks::editor
