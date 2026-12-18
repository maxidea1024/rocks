## 17. 결정 사항

| ID | 결정 | 상태 |
|---|---|---|
| VD1 | 등록은 모듈 등록 함수의 `Register(핸들…)` + Policy `cvar-registration`. 정적 초기화 때 스스로 목록에 붙는 방식(프롬프트의 "변환 순간 등록")은 쓰지 않는다. 이유: 엔진 전역 생성자 금지 원칙(Config 5.1·Trace T3), 정적 라이브러리에서 참조 없는 .cpp의 변수가 링크에서 빠지는 문제, 모듈 해제 때 목록 정리 문제 | 결정됨(2026-11-18, 사용자 — 권장안) |
| VD2 | 이름: 타입은 `CVar<T>`(업계 공용어), namespace `rocks::cvar`(2026-11-18 사용자 확인). 콘솔 이름은 Config D7의 소문자 점 경로(`render.shadow.distance`)이고 UE식 `r.ShadowDistance`는 쓰지 않는다. 프롬프트의 `cvar::Registry`·`cvar::Snapshot`은 기존 `ConfigContext`·`ConfigSnapshot`이 맡는다(같은 것에 이름 둘을 두지 않는다) | 결정됨(2026-11-18, 사용자 — 권장안) |
| VD3 | 입력 형식은 JSON `Settings` 섹션·`--set`(Config D1). 프롬프트의 ini `LoadIni`·`-cvar=`는 두지 않는다 | 권장안 |
| VD4 | 층 순서는 6.1절. 품질 묶음은 프로젝트 파일보다 강하다(구현과 같다. UE는 반대 — 프로젝트 ini가 이긴다). Config 3.1 표 비고의 "UE처럼 프로젝트보다 약하다"는 구현·표와 어긋나므로 고친다 | 권장안 |
| VD5 | Config의 `DevelopmentOnly`를 `Cheat`로 합친다(출시 빌드 제거 + 개발 빌드 치트 허용 검사). 치트 허용 상태는 복제 CVar `cheat.enabled` 하나 | 권장안 |
| VD6 | 모든 CVar가 snapshot에 든다. `RenderRead` 플래그는 CVar에서 없앤다(설정 struct 필드에는 남는다) | 권장안 |
| VD7 | `Get()`은 스레드에 묶인 snapshot을 읽는다. 묶음 없는 `Get()`은 Fatal | 권장안 |
| VD8 | 쓰기는 어느 스레드에서나(검증 즉시, 적용은 Sync). Config 5.3 "게임 lane 밖 쓰기 API 없음"을 바꾼다 | 권장안 |
| VD9 | 변경 알림은 `Watcher`와 Sync당 한 번의 `OnSynced`. 변수별 구독 콜백은 없앤다 | 권장안 |
| VD10 | 도움말·이름·범위·기본값·`Validate`를 컴파일 때 검사한다(프롬프트는 등록 때) | 권장안 |
| VD11 | enum 이름은 리플렉션 enum → ADL `CVarEnumNames` 순서 | 권장안 |
| VD12 | 치트 명령: 지금은 `cvar::Command` 빌더, CU2 뒤 `CheatSet` 리플렉션 함수가 기본형 | 권장안 |
| VD13 | ThreadSanitizer는 macOS CI 작업에서 돌린다(Windows Clang은 TSan이 없다). 짝 어긋남 0건 단언은 모든 플랫폼 시험이다 | 권장안 |
| VD14 | 프리셋 구성원은 항목에서 자동. `Quality.json5`은 값만 바꾼다 | 권장안 |
| VD15 | `RequiresRestart`를 두지 않고 `BootCVar` + `UserSetting()`(봉인 뒤 다음 실행용 사용자 값 저장)으로 대신한다 | 권장안(리뷰 반영) |
| VD16 | 범위는 변수마다 값 하나. 층 스택은 Global에만 | 권장안(리뷰 반영) |
| VD17 | `Register`는 새 칸만 더한 snapshot을 즉시 게시한다. 칸이 없는 snapshot의 `Get()`은 기본값 | 권장안(리뷰 반영) |
| VD18 | 스레드 안전성은 10.1절의 세 원칙(가변 상태 단일 소유·게시물 불변·핸들 상수)으로 보장하고, worker는 snapshot 참조를 쥔다 | 권장안(사용자 요구 2026-11-18) |
