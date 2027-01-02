#pragma once

#include <Base/Types.h>

namespace rocks {

// 레벨의 HLOD 굽기를 시작하지 않은 까닭이다(Docs/Design/Hlod 3.6–3.8절).
enum class HlodBakeRefusal : uint8 {
    None,
    // 레벨에 스트리밍 셀이 없다.
    NoCells,
    // 층을 열 수 없다(HlodLevelBake::Layers의 error).
    LayerUnreadable,
    // 층의 값이나 부모 사슬이 어긋났다(Layers의 problem).
    LayerInvalid,
    // 격자가 어긋났다(Plan의 problem).
    GridInvalid,
    // 굽기 결과(LevelHlodData)를 읽지 못했을 수 있다(Target의 unreadFiles — HlodDataUnreadable).
    DataUnreadable,
    // 선택이 다른 하던 일이 남아 있다(Job의 PendingChoice — HlodJobPending).
    JobPending,
    // 고른 것만 구울 수 없다(HlodLevelBake::Partial의 problem — HlodPartialRefused).
    PartialRefused
};

} // namespace rocks
