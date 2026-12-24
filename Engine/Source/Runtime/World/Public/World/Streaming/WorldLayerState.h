#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 월드 층의 실행 중 상태다(UE EDataLayerRuntimeState — Docs/Design/WorldStreaming 2.4.2절). 값의
// 순서가 뜻이다: 큰 쪽이 더 많이 켜진 상태이고, 부모 사슬의 실효 상태는 최솟값이다.
ROCKS_ENUM(ScriptType)
enum class WorldLayerState : uint8 {
    // 이 층만 든 셀은 읽지 않는다.
    Unloaded = 0,
    // 셀을 읽어 준비만 한다(World에 편입하지 않는다).
    Loaded = 1,
    // 셀을 World에 편입한다.
    Activated = 2
};

} // namespace rocks
