#pragma once

#include <Base/Types.h>

namespace rocks {

// LevelLightingRegistry 관측 값이다(시험·진단 — Docs/Design/Ignis 14.6.8절).
struct LevelLightingRegistryStats {
    // 올린 자료 수다.
    uint32 registered = 0;
    // 자료를 올린 누적 수다. 같은 수의 자료가 다른 것으로 바뀌었는지 안다.
    uint64 registrations = 0;
    // 처음 읽기를 기다리는 자료 수다(요청 중·manager 묶기 대기). 올렸거나 실패한 자료의 새 판을
    // 읽는 동안은 세지 않는다.
    uint32 pending = 0;
    // 다시 구운 파일의 새 판을 기다리는 지난 자료 수다(에디터 — 14.16.3절). LevelLightingRegistry::
    // MaxOutdatedUpdates번을 넘게 기다린 것은 세지 않는다. 화면이 곧 바뀌므로 capture와 유휴 대기는
    // pending과 더해 본다.
    uint32 outdated = 0;
    // 올리지 못한 자료 누적 수다(로드·형·Validate 실패). 새 판을 읽지 못한 것도 알릴 때마다 센다.
    uint64 failed = 0;
    // 버린 늦은 callback 누적 수다(내린 뒤·다시 편입한 뒤의 Cancelled·늦은 성공).
    uint64 staleNotices = 0;
    // 중복 키 Warning 누적 수다(Level마다 한 번).
    uint64 duplicateWarnings = 0;
    // 광원 키 테이블을 만들려고 World를 훑은 누적 수다(에디터 유효성 판정 — 14.9.10절).
    uint64 lightScans = 0;
    // UpdateValidity가 답을 살핀 누적 수다(에디터 유효성 판정 — 셸 배선 확인).
    uint64 validityUpdates = 0;
};

} // namespace rocks
