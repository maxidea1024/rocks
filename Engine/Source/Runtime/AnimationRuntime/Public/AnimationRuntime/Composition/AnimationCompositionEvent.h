#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionHandle.h>
#include <Object/AssetId.h>

namespace rocks {

struct ClipEvent;

// 이벤트를 부르는 시점이다(Docs/Design/AnimationComposition 8.1절).
enum class AnimationCompositionEventPhase : uint8 {
    // 일반 이벤트다.
    Triggered,
    // 구간 이벤트가 끝났다.
    Ended,
    // 구간 이벤트가 시작했다.
    Began,
    // 구간 이벤트가 진행 중이다. 프레임마다 한 번이다.
    Ticked
};

// 재생기가 내는 이벤트 하나다.
struct AnimationCompositionEvent {
    AnimationCompositionHandle handle;
    AssetId asset;
    AnimationCompositionEventPhase phase = AnimationCompositionEventPhase::Triggered;
    // 재생기의 BeginFrame이나 소멸까지 유효하다.
    const ClipEvent* event = nullptr;
    // 구간 이벤트의 시작, 진행, 끝을 잇는 번호다. 재생과 immediate마다 따로 센다. 일반 이벤트는
    // 0이다.
    uint64 instanceId = 0;
    // 구간 이벤트가 이번 프레임에 끝(역재생이면 시작)에 닿았는지다.
    bool reachedEnd = false;
    // 즉시 이벤트(8.2절)인지다.
    bool immediate = false;
};

} // namespace rocks
