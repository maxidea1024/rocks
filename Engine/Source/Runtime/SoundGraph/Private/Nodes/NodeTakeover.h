#pragma once

#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphTypes.h>

// 그래프 밖 자원(신호 버스 링·파일 쓰기 칸·clip 디코더)을 새 노드가 넘겨받는 노드의 페이드 짝이다
// (Docs/Design/AudioSystem 3.60b절). 자원은 쓰는 쪽(또는 읽는 쪽)이 하나여야 하므로 페이드 동안에도
// 한 노드만 만진다. 생성기는 블록마다 새 인스턴스를 먼저, 옛 인스턴스를 뒤에 돌린다. 새 노드가 이
// 블록의 표본을 scratch에 두고, 옛 노드가 그것을 읽는다.
//
// scratch는 노드 상태 뒤에 있다(상태 byte는 init에서 0이고 carry가 새 노드의 주소를 다시 정한다).
namespace rocks::soundgraph::nodes {

struct NodeTakeover {
    // 옛 노드: 자원을 넘겨받은 새 노드의 짝이다(넘기지 않았으면 null).
    const NodeTakeover* next = nullptr;
    // 새 노드: 자원을 넘겨받았다.
    bool taken = false;
    // 새 노드: 이 블록에 scratch를 채웠다.
    bool filled = false;
    uint8* scratch = nullptr;

    // 옛 노드가 새 노드의 scratch를 읽어야 하는 블록인가.
    bool Follows(const SoundNodeContext& context) const noexcept {
        return next != nullptr && next->taken && context.fade.IsRetiring();
    }

    // 새 노드가 scratch를 채워야 하는 블록인가.
    bool Leads(const SoundNodeContext& context) const noexcept {
        return taken && context.fade.IsActive() && !context.fade.retiring;
    }
};

// 상태를 복사한 뒤 짝을 잇는다. to의 scratch 주소는 새 노드 것이다.
inline void LinkNodeTakeover(NodeTakeover& to, NodeTakeover& from, uint8* scratch) noexcept {
    to = NodeTakeover{nullptr, true, false, scratch};
    from.next = &to;
}

// 모든 출력 칸의 byte 수(칸마다 8 byte 정렬)다.
inline usize OutputMirrorBytes(const SoundNodeLayout& layout) noexcept {
    usize bytes = 0;
    for (uint32 pin = 0; pin < layout.outputCount; ++pin) {
        bytes += (SoundSlotBytes(layout.outputs[pin].type) + 7) / 8 * 8;
    }

    return bytes;
}

// 출력 칸 전부를 scratch에 둔다(새 노드 — OutputMirrorBytes byte).
inline void CaptureOutputs(const SoundNodeLayout& layout, const SoundNodeContext& context,
                           uint8* scratch) noexcept {
    for (uint32 pin = 0; pin < layout.outputCount; ++pin) {
        const usize bytes = SoundSlotBytes(layout.outputs[pin].type);
        platform::MemoryCopy(scratch, context.outputs[pin], bytes);
        scratch += (bytes + 7) / 8 * 8;
    }
}

// 새 노드가 둔 출력 칸 전부를 자기 출력으로 낸다(옛 노드).
inline void ReplayOutputs(const SoundNodeLayout& layout, const SoundNodeContext& context,
                          const uint8* scratch) noexcept {
    for (uint32 pin = 0; pin < layout.outputCount; ++pin) {
        const usize bytes = SoundSlotBytes(layout.outputs[pin].type);
        platform::MemoryCopy(context.outputs[pin], scratch, bytes);
        scratch += (bytes + 7) / 8 * 8;
    }
}

} // namespace rocks::soundgraph::nodes
