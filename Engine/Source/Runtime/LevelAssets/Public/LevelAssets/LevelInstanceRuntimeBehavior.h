#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 레벨 인스턴스를 게임에서 읽는 법이다(UE ELevelInstanceRuntimeBehavior —
// Docs/Design/WorldStreaming 3.8절). 바깥 레벨이 스트리밍 레벨일 때만 두 값의 동작이 다르다.
ROCKS_ENUM()
enum class LevelInstanceRuntimeBehavior : uint8 {
    // 쿠킹이 안쪽 Actor를 바깥 레벨의 셀에 나눠 담는다(UE Partitioned). 이 Actor 자신은 쿠킹 결과에
    // 없다. 바깥 레벨이 스트리밍 레벨이 아니면 Standalone과 같다.
    Embedded = 0,
    // 늘 별도 Level로 읽는다(UE LevelStreaming).
    Standalone = 1
};

} // namespace rocks
