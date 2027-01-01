## 19. 시험과 수용 기준

**컴파일 성공**: 1절·4절·11절의 예시가 그대로 컴파일된다.

**컴파일 실패 시험**(`Rocks.ToolTests native`의 실제 컴파일 실패 하네스 — CompilerDiagnostics "실제 강제와 수용 기준" 3항. 기대 메시지 문자열이 진단에 있어야 통과, 문법 오류 실패는 불인정): bool에 `Range`, String에 `Clamp`, `auto`로 빌더 받기, 도움말 없음, 이름 문법 위반, 기본값 범위 밖, `Range` 없는 `Clamp`, 이름 표 없는 enum, enum `Count`와 표 크기 불일치, 프리셋 항목 타입 불일치, `BootCVar::Set`, 프리셋 항목·`ScopedOverride`에 `BootCVar`, `BootVarBuilder::Cheat`, 같은 등급 두 번.

**Policy**: CVar 소스의 새 `#define` 0개(`#pragma once` 제외), `cvar-registration` 양성·음성 사례.

**동작 시험**(Debug·각 플랫폼):
- 등록: 같은 핸들 재등록 멱등, 같은 이름 다른 타입 `TypeMismatch`, 등록 안 된 핸들 `Get()` Fatal(사망 시험).
- enum: 파일의 `"High"`가 적용되고 `Get()`이 `ShadowQuality::High`, 표시 `3 (High)`, 표 밖 값 거부.
- 검증: 파일의 범위 밖 값 거부, `Clamp()` 변수는 보정 + `Clamped`, `Validate` 위반 거부.
- 미해결: 오타 이름이 `ReportUnresolved`에 did-you-mean과 함께 나온다. 늦게 등록한 변수에 대기 값이 적용되고 `LateBound`가 남는다.
- 층: 세션 > 기기 프로필 > 프로젝트. 콘솔 `reset` 뒤 세션 값이 드러난다. Explain에 `파일:줄:열`. `ClearLayer(Hotfix)`로 핫픽스 롤백.
- 권한: 치트 꺼짐에서 콘솔 쓰기 거부, 클라이언트에서 `Replicated()` 콘솔 쓰기 거부, Server 층 값이 클라이언트 콘솔 값을 이긴다.
- 부팅: 봉인 전 파일·`--set` 값 적용, 봉인 뒤 콘솔·`Set` 거부 + `BootSealed`, 봉인 뒤 파일 층(hot reload·사용자 층) 변경은 대기 목록에 오르고 `Get()` 불변·되돌리면 대기 없어짐, 기기 프로필 재적용은 `BootValueIgnored` 한 번·대기 없음, 봉인 전 `Get()` assert(사망 시험).
- 범위: global=90, world=100, player1=110, player2(상속)=100. world 파괴 뒤 player2=90.
- 프리셋: 묶음을 0으로 바꾸면 구성원이 Quality 층 값이 되고 프로젝트 값을 이긴다. 정의되지 않은 등급 거부. 순환·자기 참조 묶음과 항목이 겹치는 두 묶음은 `Register` 거부. 같은 입력의 새 문맥은 같은 결과. 조합 검증 상호작용이 멈추지 않으면 8회 뒤 `GroupNoConverge` 한 번.
- Watcher: 첫 호출 true, 변경 없으면 false, 변경 뒤 true.
- ScopedOverride: 중첩 후 어떤 순서로 풀어도 원래 값.
- Dump 왕복: `DumpOverrides` 출력을 빈 문맥에 다시 읽으면 유효값이 같다.
- 스트레스: 게임 스레드가 프레임마다 변수 두 개를 짝으로 바꾸고(`a = n`, `b = -n`) Sync, 렌더 스레드가 프레임 gate마다 묶음을 바꿔 계속 읽는다. 짝 어긋남 0건을 단언한다. 순서는 명시 gate로 만들고 sleep·경쟁 운에 기대지 않는다. macOS CI에서 TSan 경고 0건(VD13).
- 스레드: 다른 스레드의 `Set`과 게임 lane의 `Register`·`DestroyScope`·Sync를 gate로 엇갈려 돌린다. 등록 직후 같은 프레임 `Get()`, 이전 snapshot에서 새 변수 `Get()`(기본값), 파괴된 범위 id로 읽기, 프레임보다 오래 사는 작업의 묶음 수명(Asan 없이도 참조 계수 단언), 묶음이 남은 채 문맥 파괴 Fatal(사망 시험). 문맥 lane 묶음(개정 22): 묶음 안에서 그 문맥의 `RegisterDynamic`·Sync 뒤 같은 범위에서 새 값이 보이고 다른 문맥의 Sync는 묶음을 바꾸지 않으며, 풀면 앞 게임 lane의 최신 snapshot(그 사이 Sync 포함)으로 돌아가고, 중첩(lane 안 `SnapshotBinding`·lane 안 lane)이 LIFO로 앞 깊이를 되돌리고, 다른 스레드에서 만들면 Fatal(사망 시험).
- 지역 핸들: 함수 안 핸들을 `Register`하면 `InvalidArgument`.
- 출시 규칙: Debug에서 `releaseRules`를 켜면 `Cheat()` 변수가 콘솔·dump에 없고 쓰기가 거부되며 `Get()`이 기본값이다. 출시 규칙에서는 콘솔 입력(`ExecuteConsoleLine`·`ConsoleInputPort::Execute`)과 hot reload(`ConfigFileReloader::Start`)가 `Unsupported`다. `allowConsoleInRelease`를 켜면 콘솔 입력은 일반 변수와 명령을 받고, 치트 변수와 명령은 실행·자동 완성·`cvar.find`·`cvar.explain` 어디에도 없으며(`Unknown`), 콘솔 읽기 전용과 클라이언트의 `Replicated()` 쓰기 거부, hot reload의 `Unsupported`는 그대로다(`CVar_ReleaseConsoleIsOptIn`).
- **시험 fixture의 규칙 명시**(개정 18): `ConfigContextOptions::releaseRules`의 기본은 빌드 구성을 따른다(Release 구성이면 true). 개발 규칙 동작(콘솔 입력·hot reload·`DevelopmentOnly` 층 쓰기)을 보는 시험은 fixture를 `releaseRules = false`로 명시해 만든다(시험 도우미 `DevelopmentRules(options)`). 그래서 같은 시험이 모든 구성에서 개발 규칙 로직을 시험한다. 출시 규칙 시험이 `releaseRules = true`를 명시하는 것과 대칭이고, 제품 기본값은 바꾸지 않는다.
- **출시 빌드 치트 계약**(Release 구성에서 도는 시험 — `if constexpr (IsReleaseBuild)` 분기, 개발 분기는 그대로): `Cheat()` 핸들·치트 명령의 `Register`는 성공하지만 등록되지 않는다(이름으로 못 찾고 콘솔에서 모르는 이름 — `Unknown`), `Get()`은 기본값, `Set`은 `Unsupported`, 치트 명령의 `BindCommand`·`UnbindCommand`는 성공하는 무동작이고 대상 함수는 불리지 않는다, `Cheat` 성질의 `RegisterDynamic`은 `Unsupported`(부팅 동적 변수의 `Cheat`도 규칙 검사보다 먼저 `Unsupported`).
- **시험 정리**: 범위·명령 대상을 만드는 시험은 `REQUIRE`가 실패해 일찍 끝나도 범위를 파괴하고 대상을 푼다(ScopeExit — 범위가 남거나 대상이 묶인 채 문맥을 파괴하면 Fatal이라, 시험 하나의 실패가 전체 실행을 멈추지 않게 한다).
- **Release 구성의 컴파일 시점 제거**(2026-11-19 확인, 개정 18): Release Foundation 빌드(`Rocks.Build.Cli build --configuration Release --target Foundation`)의 실행 파일에 치트 핸들의 도움말(`Spawn things`·`Scoped god mode`·`Invulnerable player`)과 이름(`render.rule.cheat`·`cheat.scope.god`), 치트 명령 함수의 문자열이 없다(바이너리 문자열 검색). 제품 코드는 바꾸지 않았다. 위 시험(개발 규칙 명시·출시 치트 계약)을 Release 구성에서 돌려 CVar_·Config_·TraceControl_ 실패 0건을 확인한다.
