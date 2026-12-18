## 21. 기존 콘솔 설정에서 이전

| 지금(Config CF2) | 이전 뒤 |
|---|---|
| `ConsoleSettingDefinition` + `RegisterConsoleSetting` | 정적 이름은 `CVar<T>` 핸들, 동적 이름은 `RegisterDynamic` |
| `ConsoleValue(id)`·`FindConsoleSetting(name)` | `Handle.Get()`, 도구용 이름 조회는 남긴다 |
| 플래그 `ConsoleReadOnly`·`UserConfig` | 빌더 `ConsoleReadOnly()`·`UserSetting()` |
| 플래그 `RestartRequired` | `BootCVar` + `UserSetting()`(VD15) |
| `DevelopmentOnly` | `Cheat()`(VD5). 출시 규칙의 "등록은 하되 숨김·고정"은 `releaseRules` 시험 동작으로 남고, 실제 출시 빌드는 등록하지 않는다 |
| `StartupOnly` | `BootCVar<T>` |
| `RenderRead` | 없음(모든 CVar가 snapshot에 — VD6) |
| `QualityMember` | 프리셋 항목에서 자동(VD14) |
| 이름 → `FieldValue` snapshot | 번호 조각 snapshot(설정 struct 블록은 유지) |
| 변수별 `Subscribe` 콜백 | `Watcher`·`OnSynced`(VD9) |
| 범위 임시 변경 = 콘솔 층 + 태그 | Scoped 층 |

하위 호환 경로는 두지 않는다. 쓰는 곳(LogHost·TraceControl·HostConfig·시험)을 CVR7에서 한꺼번에 바꿨다(20절 CVR7 메모).

이전 뒤의 규칙 변화(CVR7):
- 독립 콘솔 설정은 모두 CVar 칸에 든다(정적 이름은 핸들, 동적 이름은 `RegisterDynamic`). 이름 블록(snapshot의 이름으로 찾는 값)은 설정 struct 필드의 `RenderRead` 값만 담는다. 그래서 콘솔 설정 플래그 `RenderRead`는 필드에만 뜻이 있다.
- `StartupOnly`·`RestartRequired`·`DevelopmentOnly`·`UserConfig`·`ConsoleReadOnly`는 독립 설정의 정의 플래그가 아니다(동적 정의는 `cvar::VarFlags`와 `boot`). `ConsoleSettingFlags`는 설정 struct 필드의 성질과 설명(`ConsoleSettingInfo::flags`)에만 쓴다.
- 문자열 허용 값 목록이 없다. 닫힌 값 집합은 enum 변수이고 입력은 ASCII 대소문자를 무시한다(4.4절). 로깅의 `log.level`이 쓰던 `allowedValuesIgnoreCase`가 이것으로 바뀌었다.
- 검증은 `Validate`(정적 핸들 — 컴파일 때 기본값도 검사)와 범위다. 동적 변수는 범위와 타입·enum만 본다(검증 함수는 상수 평가가 필요하므로 정적 핸들에만 있다).
- 변경 알림은 `Watcher`·`OnSynced`뿐이다(7.3절).
