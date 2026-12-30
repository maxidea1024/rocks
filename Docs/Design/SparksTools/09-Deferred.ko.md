# Sparks 도구 — 미룬 것

[목차](README.ko.md)

## 13. 미룬 것(LC8 묶음 끝 — 개정 19)

각 항목의 이유·한계는 괄호의 절이 정본이다. 엔진 쪽 항목이 필요한 것은 SparksEngineIntegration 2.6절 안내 문단에서 이 절을 가리킨다.

- **엔진 연동(EI) 때:** 작업 공간 설정 파일 `SparksWorkspace.json5`(T3 — 엔진이 schema 위치를 안다), headless World fixture host와 `TestOptions`의 host 선택(9.2절), `@test` 문맥 규칙의 SL 개정(9.7절 — headless에서 `World` 사용), EI host의 enum 표기(9.7절), 에셋 경로 리터럴 자동완성(11.1절 — 에셋 사전, SE-A5·SE-G2 — 태그·액션·CVar는 개정 20), 엔진 schema의 `doc` 칸과 hover 표시(11.3·11.9절 — schema 생성 EI1).
- **측정 뒤:** 증분 문서 동기화·증분 분석·디스크 결과 보관·문서 버전별 arena(T11, 10.4·11.10절), 덮기 경로 key 색인(10.9절), 서식의 자동 줄바꿈(3절·T9 — 사용자 의견도). SL §13의 응답 목표(진단 p95 300 ms·자동완성 100 ms)를 재는 측정은 증분 분석을 착수할 때 그 단계의 첫 일로 정한다(LC7c3처럼).
- **요구 시·후속:** 명령 인자 분해를 AppInfoCommandLine 바인더로 옮기기(T5 — SE-B4), Commandlet의 표준 출력을 SE-B7 API로 옮기기(T2 — 그 프로그램의 일), 보간 `${ }` 안 서식(8.1절), `sparks test --verbose`의 Log 출력(9.7절), 편집기 명령의 최상위 진입(9.4절), manifest 잠금의 배타 열기 모드(7.4절 — PlatformBase), stage 지시 corpus 사례의 CLI 비교(6절), hook·attribute·`this`의 hover(11.9절), 빠른 수정의 handler 골격·`Soft` 로드·`@formerly`·rename(L3)(11.7절), 편집의 `documentChanges`(문서 버전 — 11.11절), 단일 파일 모드(12.3.2절), 확장의 자동 시험 하니스(12.5절).
- **다른 시스템 요청(개정 21):** PUR7([Plume](../Plume/README.ko.md) 23.1절 — 필요 시점 Plume PU15): 효과 자산의 User 매개변수 이름 자동완성과 같은 매개변수의 형 검사. 엔진이 효과 자산의 User 매개변수 표를 사전으로 내보내고(ScriptRuntime 24장 EI5h 사전 대조 틀 — 에셋 사전 옆), 언어 서버가 리터럴 인자 자동완성(11.6절)과 진단으로 쓴다. 스크립트 쪽 효과 API(Sparks 노출)는 Plume 단계에서 정한다.
- **SL §13에 있고 LC8이 하지 않은 것:** hover의 단위·하드 의존 크기·bundle·이벤트 발행 측 표시, 디버거(DAP — SE-B10, EI7), SL 13.1절의 test 패키지 배치(지금은 일반 패키지의 `@test` — EI의 World fixture와 함께 정한다).
