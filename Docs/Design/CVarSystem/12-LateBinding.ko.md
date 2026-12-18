## 12. 지연 바인딩과 진단

- Config 파일·`--set`에 아직 등록되지 않은 이름이 있으면 대기 값으로 둔다(Config 5.1). 나중에 등록되면 `Register`가 바로 검사·적용하고 `LateBound` 진단(정보)을 남긴다. 늦게 로드된 플러그인 변수도 같다.
- `ConfigContext::ReportUnresolved()`는 호스트가 `CompleteStartup` 바로 뒤에 부른다. 남은 대기 이름마다 `UnresolvedName` 진단을 남기고, 등록된 이름 중 편집 거리가 가장 작은 것(거리 ≤ `MaxSuggestionDistance` = 3)을 `did you mean 'render.shadow.distance'?`로 붙인다. 편집 거리 함수는 Core 텍스트 유틸리티의 `EditDistance`(OSA — 제한된 Damerau-Levenshtein, 인접 두 글자 맞바꾸기 하나가 1)다. 명령줄 이름 제안([AppInfo·CommandLine](../AppInfoCommandLine/README.ko.md))과 같은 함수이고, CVar는 대소문자를 구분해 비교한다(콘솔 이름은 소문자 규칙).
- 모든 거부·보정은 Config 진단(`ConfigDiagnostic` — 출처·코드·이름·메시지)으로 모으고 Log API로 기록한다(영어). `TakeDiagnostics()`는 모은 진단을 꺼내고 비운다.

| 코드 | 경우 |
|---|---|
| `ValueOutOfRange`·`Clamped` | 범위 밖 거부 / `Clamp()` 보정 |
| `InvalidEnum`·`ValidationFailed`·`InvalidSetting` | enum 표 밖 / `Validate` 위반 / 형식 오류 |
| `CheatsDisabled`·`ReplicatedOnClient`·`ConsoleReadOnly` | 권한(13절) |
| `BootSealed`·`ScopeNotAllowed` | 9절·8절 |
| `UndefinedLevel`·`GroupNoConverge` | 11절·10절 |
| `LateBound`·`UnresolvedName` | 이 절 |
| `GroupConflict` | 묶음의 묶음 순환·자기 참조, 두 묶음이 같은 항목(11절 — `Register` 거부) |
| `QualityLowered` | 정보: 조합 검증이 펼칠 등급을 낮췄다(11절 — 같은 결과는 다시 내지 않는다) |
| `RestartRequired` | 봉인 뒤 파일 층(사용자 층 포함)이 부팅 변수를 바꿨다 — 재시작 대기(9절) |
| `BootValueIgnored` | 봉인 뒤 파생·휘발 층이 부팅 변수를 바꾸려 했다 — 지금 값 유지(9절) |
