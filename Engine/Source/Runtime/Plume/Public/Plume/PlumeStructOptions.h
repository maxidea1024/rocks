#pragma once

namespace rocks {

// 구조체 등록 선택이다(PlumeTypeRegistry::RegisterStruct — PUD124,
// Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.23-EmitterSpawnModules.ko.md). 같은 정의 판정과
// 컴파일 키의 타입 정의에 든다(선택만 다른 재등록은 AlreadyExists).
//
// 사용 예:
//   PlumeStructOptions options;
//   options.clearEachFrame = true; // UE NiagaraClearEachFrame — 예: PlumeSpawnInfo
//   auto info = PlumeTypeRegistry::RegisterStruct("SpawnLike", members, options);
struct PlumeStructOptions {
    // 참이면 데이터셋 입력을 읽는 모든 단계(입자·시스템 갱신, 뒤의 이벤트·시뮬레이션 단계)가 이
    // 타입 속성의 입력을 읽지 않고 성분마다 0으로 시작한다(Initial·Previous 읽기도). 쓴 값은 열에
    // 남아 런타임이 그 프레임에 읽고, 쓰지 않은 갱신 커밋은 0을 지나 보낸다.
    bool clearEachFrame = false;
};

} // namespace rocks
