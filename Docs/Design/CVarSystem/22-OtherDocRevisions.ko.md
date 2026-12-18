## 22. 다른 문서 개정

| 문서 | 위치 | 개정 | 상태 |
|---|---|---|---|
| ConfigSystem | 3.1절 표·규칙 | Hotfix·Code·Scoped·Server 층, 품질 묶음 비고(VD4), "범위 임시 변경은 콘솔 층 + 태그" 규칙을 Scoped 층으로 | 반영(Config 개정 4) |
| ConfigSystem | 5.3절 | `Snapshot()` → `Acquire()`, 아무 스레드 쓰기 큐, 스레드 안전성은 이 문서 10.1절 | 반영(Config 개정 4) |
| ConfigSystem | 5절 | 이 문서로 대체한다는 안내, 플래그 표·snapshot·구독·쓰기 스레드 문단 갱신 | 반영(Config 개정 4) |
| ConfigSystem | 6.1절 | 품질 묶음 정의는 코드 `CVarGroup`, `Quality.json`은 값만 | 반영(Config 개정 4) |
| ConfigSystem | 7절 지정자 표 | `DevelopmentOnly` → `Cheat`, `StartupOnly`는 설정 struct 필드에만 | 반영(Config 개정 4) |
| UiToolkit | CU2 행 | 사용처에 치트 함수(`Cheat`·`Authority` 지정자) | 반영 |
| RenderBase | RB1 | 프레임 packet이 든 snapshot을 렌더 lane에 묶는 지점 | 반영(RenderBase 개정 13, 12절) |
| UnrealCoreFeatureAudit | 콘솔 변수·치트 행 | 이 문서 단계(CVR1–CVR8) | 반영(UE-C21·UE-C29) |
| ConfigSystem | 5절·5.1·5.3·5.4절 | CF2 구현 서술을 CVR7 뒤 동작으로(독립 설정 = CVar, `RegisterDynamic`, 구독 없앰, 호스트 등록 순서) | 반영(Config 개정 15) |
| TraceSystem | 5절 TraceControl 세션 설정 | 설정 struct `TraceCaptureSettings`(섹션 `Trace`) → `trace.*` 핸들(`BootCVar` 다섯·`CVar` 하나), 엔진 층 파일의 `"Trace"` 섹션은 이제 모르는 섹션으로 거부된다, 콘솔 명령 인자 표기(CVR6) | 반영(Trace 개정 8) |
| LoggingSystem | 9.2절 표·실행 중 변경, L17·L18, 15.1절 CVR7 행 | `log.*` 핸들 종류(enum·`BootCVar`·`Validate`), `Watch`는 `OnSynced` + `Watcher`, 설정 단계 거부 | 반영(Logging 개정 12) |
