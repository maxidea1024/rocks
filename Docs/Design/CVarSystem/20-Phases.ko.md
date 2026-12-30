## 20. 단계와 완료 기준

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| CVR1 | 핸들·빌더(4절)·enum 이름(4.4)·등록과 번호(5절)·Policy·컴파일 실패 fixture | Config CF2(구현) | 19절 컴파일 성공·실패·Policy, 등록 시험 |
| CVR2 | 조각 snapshot·스레드 묶음·`Get`·`Watcher`·`OnSynced`·아무 스레드 쓰기 큐·새 층 넷·`Clear`·`ClearLayer`·`ScopedOverride` | CVR1 | 층·Watcher·ScopedOverride·스트레스 시험 |
| CVR3 | 범위 계층·World 연결(14.2) | CVR2 | 범위 시험 |
| CVR4 | `BootCVar`·봉인·대기 값 늦은 적용·`ReportUnresolved`(Core 편집 거리)·진단 코드 | CVR2 | 부팅·미해결 시험 |
| CVR5 | `CVarGroup`·Quality 층 펼침·되풀이 한도 | CVR2 | 프리셋 시험. Config CF4는 이 묶음을 쓴다 |
| CVR6 | 콘솔 도구(Explain·find·dump·reset·enum 표시)·`cvar::Command`·치트 허용 상태·네트워크 역할·Export/Import | CVR4 | 권한·dump 왕복 시험 |
| CVR7 | 이관: `log.*`(LogHost)·`trace.*`(TraceControl)·호스트 설정을 핸들로, `RegisterConsoleSetting` 공개 경로를 `RegisterDynamic`으로. `log.*`는 로깅 문서 L18·9.2절 테이블과 맞춘다: 실행 중 값은 `log.level`(enum 핸들, 대소문자 무시 입력)·`log.levels`(`.Validate(CheckLogLevelsSyntax)`)·`log.rate_limits`(`.Validate(CheckLogRateLimitsSyntax)`)이고, 나머지 `log.mode`·`log.console.layout`·`log.file.*`(`layout`·`max_age_minutes`·`compress` 포함)는 `BootCVar`다. 레이아웃 둘은 `.Validate(CheckLogLayoutSyntax)`, 닫힌 값 집합인 `log.mode`·`log.file.format`은 enum 핸들이다. 검사 함수(c5fe9289 — `LogHost.h`·`LogLayout.h`)는 `constexpr StringView (StringView) noexcept`이고 문법만 본다(순수 함수라 런타임 카테고리 목록은 못 본다. 카테고리 목록은 실행 중에도 닫혀 있지 않으므로 모르는 접두사는 판정하지 않고, LogHost는 적용 실패(테이블 용량·해시 충돌)만 적용 때 진단한다 — 아래 CVR7 메모) | CVR6 | 기존 Config·LogHost·Trace 시험 통과 |
| CVR8 | `CheatSet`·`ROCKS_FUNCTION(Cheat)`·객체 콘솔(14.3·14.4) — 상세는 24장(CVR8a 지정자·동적 명령 처리기, CVR8b 치트 집합, CVR8c 객체 콘솔) | CVR6, CU2 | 치트 집합 등록·실행·출시 규칙 시험(24.7절) |

- CVR1–CVR7은 Core 단독(Config 모듈)이고 World 연결만 Engine이다. CVR8은 함수 리플렉션 뒤다.
- 검증은 단계마다 Debug·format·policy·바뀐 부분 시험이다. TSan은 macOS CI다.

**CVR1 구현(2026-11-18, `feature/cvar`)**
- 헤더: `Config/CVar.h`(공개 진입점) → `CVarBuilder.h`(빌더·진입점) · `CVarHandle.h`(`CVar<T>`·`BootCVar<T>`) · `CVarEnum.h`(4.4절) · `CVarDefinition.h`(타입을 지운 상수 정의·번호·검사 함수). 등록은 `ConfigContext::Register`(템플릿) → `RegisterHandles`(`Private/CVarRegistration.cpp`).
- 저장: CVR2 조각 snapshot 전까지 등록한 핸들은 CF2 독립 콘솔 설정과 같은 저장소(`ConsoleSettingState`)에 들고 핸들 정의를 가리킨다. 그래서 대기 값·층·출처·콘솔 입력·dump가 그대로 붙고, 값 검사(범위·`Clamp` 보정·`Validate`)는 컴파일 때 기본값 검사와 같은 함수(`CheckValue<T>`)를 쓴다. 성질은 CF2 플래그로 옮긴다: `BootCVar` → `StartupOnly`, `Cheat()` → `DevelopmentOnly`, `UserSetting()` → `UserConfig`, `ConsoleReadOnly()` → `ConsoleReadOnly`, 모든 핸들 → `RenderRead`(VD6). `Replicated()`는 정의에만 남는다(검사는 CVR6).
- `Get()`은 CVR1에 두지 않았다. 7.1절의 읽기는 스레드에 묶인 snapshot의 번호 칸이고(VD7 — 묶음 없는 `Get()`은 Fatal), 묶음·조각 snapshot이 CVR2이므로 그 전의 임시 경로(이름 조회·전역 문맥)는 VD7과 다른 동작을 만들고 버려질 코드다. 등록된 값은 `FindConsoleSetting`·`ConsoleValue`로 본다. 19절 "등록 안 된 핸들 `Get()` Fatal" 사망 시험은 CVR2로 넘긴다.
- 지역 핸들 거부(4.2절)를 위해 PlatformBase에 `platform::CurrentThreadStackRange()`를 더했다(Windows `GetCurrentThreadStackLimits`, macOS `pthread_get_stackaddr_np`, Android `pthread_getattr_np`).
- 진단 코드 `Clamped`(Note)·`ValidationFailed`를 더했다(12절). 기본 영역 테이블에 `cvar`·`cheat`·`obj`를 더했다(15절 — Config 5.1 테이블과 같다).
- 스펙과 다른 점: `Clamp()`를 수가 아닌 타입에 부르면 메시지가 `Clamp() is only available for numeric CVars (...)`다(4.3절 테이블은 `Range()` 문구 하나). `BootVarBuilder`에 `ConsoleReadOnly`도 없다(4.2절 목록 그대로). enum `Count` 검사는 ADL 테이블에만 건다(리플렉션 enum의 이름은 생성 메타데이터가 정한다). 수 입력과 `3 (High)` 표시는 ReflectionText 단일 값 표기가 enum 이름만 받으므로 CVR6 콘솔 도구에서 정한다.
- 19절 컴파일 실패 목록 중 프리셋 항목(타입 불일치·`BootCVar` 항목·같은 등급 두 번)은 CVR5, `ScopedOverride`에 `BootCVar`는 CVR2에서 그 타입과 함께 더한다.
- (CVR1 당시) `Register`는 즉시 게시 대신 dirty 표시 뒤 다음 `Sync`가 반영했다. CVR2에서 VD17대로 즉시 게시로 바꿨다(아래).
- `Register`의 소유 스레드 위반은 Debug assert가 아니라 모든 구성에서 `WrongThread`다(Config 관례 — 10절 문장을 이에 맞췄다).
- 리뷰 반영(2026-11-18): 핸들 힙 생성 금지(`operator new` 삭제), Policy가 직접·중괄호 초기화·쉼표 뒤 선언자·비정적 멤버·`thread_local`·`const`·`constexpr`·핸들 타입 별칭을 잡고 `Templates`도 본다. `Register`는 모든 검사·기본값 해석(Name intern 포함)을 끝낸 뒤 대기 값을 넘기고, 넘기다 실패하면 이번 호출의 진단을 되돌린다(`ConfigDiagnostics::Mark`·`Rewind` — 실패한 등록은 진단을 남기지 않는다). Release `Cheat()` 정의는 enum 스키마도 버린다.

**CVR2 구현(2026-11-19, `feature/cvar`)**
- snapshot(7.2절): `Config/ConfigSnapshot.h`. CVar 칸은 `ChunkSlotCount`(256) 칸 조각의 테이블이고, 칸은 8 byte 값(실수는 double 비트)과 세대다. String·Name 값은 불변 텍스트 블록(`CVarText`)을 조각이 참조 계수로 쥔다. 이름 블록(CF2 독립 설정과 설정 struct 필드 중 RenderRead — 설정 struct의 렌더 읽기 블록)은 따로 공유되는 불변 블록이다. CVar 핸들은 이름 블록에 들지 않는다(VD6 — 모두 CVar 칸에 든다. CVR1의 `RenderRead` 플래그는 뺐다). Sync는 바뀐 칸이 든 조각만 복사하고, 이름 블록도 바뀐 경우에만 새로 만든다. 둘 다 그대로면 snapshot을 새로 만들지 않는다.
- `Initialize`가 빈 snapshot(세대 1)을 게시하고 소유 스레드를 묶는다. 그래서 초기화 뒤 `Acquire()`는 null이 아니다(CF2의 "첫 Sync 전 null"을 바꿨다).
- 스레드 묶음(7.1절): `thread_local` 묶음은 {snapshot, 게임 lane 통로}다. 게임 lane은 게시(Initialize·Register·Sync) 때 스스로 다시 묶는다(그 스레드가 명시 묶음·다른 문맥에 묶여 있으면 그대로 둔다). `cvar::SnapshotBinding`은 LIFO로 되돌리고(중첩 깊이로 확인), 앞 묶음이 게임 lane이면 그 문맥의 최신 snapshot으로 되돌린다. 한 스레드에 문맥이 여럿이면 가장 최근에 게시·Sync한 문맥이 묶인다(10.1절). 묶음 수는 문맥의 통로(`WriteChannel` — 문맥과 snapshot들이 공유)가 원자 계수로 세고, 문맥 파괴 때 0이 아니면 Fatal이다.
- `Get()`(7.1절): 묶음 → 조각 테이블 → 조각 → 칸. 묶음 없음 Fatal, 번호 없는 핸들은 게임 lane에서 Fatal·다른 스레드에서 기본값, 칸 없는 snapshot은 기본값이다. Name 변수의 기본값은 None이다(Name은 문맥 pool의 토큰이라 핸들이 상수로 담을 수 없다 — 칸이 있으면 등록 때 intern한 기본값이다). `BootCVar::Get()`도 같은 칸을 읽는다(봉인 블록은 CVR4).
- 쓰기 큐(6.2절, VD8): 통로의 잠금 큐 하나에 다른 스레드의 `Set`·`Clear`·`ClearLayer`와 소유 스레드의 층 입력(`AddLayerText`·`AddAssignment`·`Unset`·`ReplaceLayerText`)이 모두 넣은 순서대로 든다(한도 `MaxQueuedChanges`는 다른 스레드의 쓰기에만 건다 — 넘으면 `Busy`. 기기 프로필은 빼기와 새 값을 한꺼번에 넣는다). `Set`은 바로 범위·`Validate`·층 권한을 검사하고(값 표기를 만들어 콘솔 이름 입력으로 넣는다), Sync가 꺼낼 때 소유 스레드에서 다시 검사해 진단(`Clamped` 등)을 남기고 거부되면 버린다. 같은 (층, 태그)의 `Set`은 앞 `Set`을 바꾼다. 다른 스레드에서 쓰려면 문맥 allocator가 동시 호출을 받아야 한다.
- 층(6.1절): `Hotfix`·`Code`·`Scoped`·`Server`를 더했다. `ScopedOverride`는 `scoped.<번호>` 고유 태그로 Scoped 층에 쓰고 소멸 때 그 태그를 지운다.
- Sync 순서(10절): hook → 큐 꺼내기·재검사 → 적용·유효값 계산(묶음 펼침 반복은 CVR5) → 바뀐 칸 세대 → 게시·다시 묶기 → 명령·CF2 구독 콜백 → `OnSynced`. `OnSynced`는 바뀐 것이 없는 Sync에도 빈 목록으로 부른다. hot reload hook은 `ReplaceLayerText`로 새 큐에 (빼기, 새 입력)을 한꺼번에 넣는다.
- `Set`의 오류는 `Result`의 `ErrorCode`이고 거부 이유는 `SetOptions::reason`이다(6.2절 — 개정 7).
- CF2 이관(21절): `Snapshot()`은 `Acquire()`로 바꿨다(snapshot 구조가 바뀌어 같은 API를 둘 수 없다 — RenderBase와 시험을 함께 바꿨다). 변수별 `Subscribe`는 남겼다: 21절대로 쓰는 곳(LogHost)을 CVR7에서 핸들·`OnSynced`·`Watcher`로 한꺼번에 옮긴다(LogHost의 `log.*`는 아직 핸들이 없는 CF2 독립 설정이라 지금 옮기면 CVR7에서 한 번 더 바꾼다).
- 넘긴 것: `Get(scope)`·`SetOptions::scope`(CVR3), 봉인 뒤 `BootSealed`·불변 부팅 블록(CVR4), 묶음 펼침 반복(CVR5), 권한(치트 허용·복제) 적용 때 재판정(CVR6 — 지금 적용 때 다시 보는 권한은 층 권한뿐이다), 렌더 lane이 프레임 packet snapshot을 묶는 연결(RenderBase RB1 — RenderBase는 Config를 모른다, 16절 엔진 연결)·Task 작업 문맥 슬롯으로 worker에 묶음 넘기기(16절), 묶음 없는 `Set`의 프로세스 기본 문맥(6.2절 — CVR7에서 `MakeProcessDefault`로 넣었다, `HostSettings`가 정한다), macOS TSan(CI).

**CVR4 구현(2026-11-19, `feature/cvar`)**
- 봉인(`ConfigContext::CompleteStartup`)은 `BootCVar`의 지금 값을 부팅 블록(조각 테이블 — `ConfigSnapshot::FindBootSlot`)으로 굳혀 게시한다. 봉인 뒤 snapshot은 모두 같은 부팅 블록 조각을 공유하고(`IsSealed()`), `BootCVar::Get()`은 부팅 블록 칸을 읽는다. 봉인 전 `Get()`은 Debug·Development에서 Fatal이다(출시 빌드는 지금 칸을 읽는다). 봉인 뒤에 등록한 부팅 변수는 등록 때 값(대기 값 포함)으로 부팅 블록에 굳는다. 두 번째 `CompleteStartup`은 무동작이다.
- 봉인 뒤 직접 쓰기(콘솔·코드·범위 임시 변경 층 — 콘솔 입력·이름으로 하는 대입)는 넣을 때 Error `BootSealed`로 거부한다. 메시지는 콘솔 안내 문구(`is a boot variable; set it in a config file or with --set and restart` — 이름 뒤에 붙인다)다. 다른 스레드의 쓰기는 꺼낼 때 다시 검사한다. Sync의 다시 합치기는 이 검사를 하지 않는다(봉인 전에 들어간 콘솔 값이 봉인 뒤 Sync에서 빠지지 않게). `CVar<T>::Set`·`ScopedOverride`는 `BootCVar`에 컴파일 단계에서 막혀 있다.
- 파일 층 변경은 CF3 재시작 대기(`GetPendingRestarts`·Note `RestartRequired`), 파생·휘발 층은 `BootValueIgnored` 그대로다. `UserSetting()` 부팅 변수의 사용자 층 쓰기는 대기로 오른다.
- Explain·dump 자료: `ConfigContext::DescribeConsoleSetting`(`ConsoleSettingInfo` — 이름·도움말·종류·지금 값·`boot`(`[boot]`)·재시작 대기 값(`pending restart: <값>`)). 표시는 CVR6 콘솔 도구다.
- 대기 값 늦은 적용: 등록 때 대기 값이 적용되면 Note `LateBound`(독립 콘솔 설정·CVar 모두 — 출처는 가장 강한 입력).
- `ReportUnresolved()`: 적용 중인 입력의 콘솔 이름(파일 `Settings` 멤버·콘솔 이름 대입) 중 등록되지 않은 이름마다 한 번 Warning `UnresolvedName`, 편집 거리 `MaxSuggestionDistance`(3) 이하의 가장 가까운 등록 이름(같으면 byte 순서로 앞, 출시 규칙에서 숨긴 것 제외)을 `did you mean '...'?`로 붙인다. 반환은 보고한 이름 수다. `HostSettings::CompleteStartup`이 봉인 바로 뒤에 부르고 경고를 기록한다.
- 편집 거리: Core·다른 모듈에 없어 Core 공용 `Core/Text/EditDistance.h`의 `EditDistance(left, right, limit, EditDistanceCase)`를 만들었다(AppInfoCommandLine 확정 스펙과 같은 함수 — byte 단위 OSA, 대소문자 구분 또는 ASCII 대소문자 무시, 한도 폭 띠만 계산 — 할당 없음). 한도를 넘으면 한도 + 1을 돌려주고, 한도가 `MaxEditDistanceLimit`(32)보다 크면 그 값으로 줄여 계산한다(더 먼 거리는 "멀다"로만 답한다). 전체 행렬 OSA 기준과의 전수 대조 시험을 붙였다(UE `Algo::LevenshteinDistance` 대응 — UE는 맞바꾸기가 없다).
- 진단 코드: `BootSealed`·`LateBound`·`UnresolvedName`을 더했다(CVR2의 `InvalidEnum`·CVR1의 `Clamped`·`ValidationFailed`와 함께). `CheatsDisabled`·`ReplicatedOnClient`(CVR6), `ScopeNotAllowed`(CVR3), `UndefinedLevel`·`GroupNoConverge`(CVR5)는 그 단계에서 쓰기 시작할 때 더한다(쓰지 않는 코드를 미리 두지 않는다). `ConsoleReadOnly`·`ValueOutOfRange`·`InvalidSetting`·`RestartRequired`·`BootValueIgnored`는 이미 있다.
- `TakeDiagnostics(out)`: 모은 진단을 out 뒤에 옮기고 문맥의 모음을 비운다(`ConfigDiagnostics`는 복사·이동이 없으므로 출력 인자다).

**CVR4 리뷰 반영(2026-11-19)**
- `CompleteStartup`은 큐에 남은 쓰기가 있으면 `Busy`다(같은 프레임의 쓰기가 봉인에서 빠지고 다음 Sync에서 `BootValueIgnored`·재시작 대기로 바뀌던 것). 두 번째 호출은 무동작이다.
- 봉인 뒤 바로 쓰는 층(콘솔·코드·범위 임시 변경)으로 들어온 아직 등록되지 않은 이름의 값은 그 이름을 부팅 독립 콘솔 설정(`BootCVar`·CF2 `StartupOnly`·`RestartRequired`)으로 등록할 때 받지 않고 Error `BootSealed`를 남긴다(늦은 등록으로 `BootSealed`를 우회하던 것). 뒤 Sync에서도 그 값은 닿지 않는다.
- 바로 쓰는 층의 문서 입력에 부팅 값이 하나라도 있으면 문서 전체를 거부한다(의도 — 지금 호출자 없음, 9절 테이블·`AddLayerText` 주석).
- `CheckConsoleLayer`는 출시 규칙의 `DevelopmentOnly` 판정을 `BootSealed`보다 먼저 한다.
- 편집 거리는 확정 스펙(AppInfoCommandLine 14.4절)대로 `EditDistance`(OSA·비교 방식 인자)로 바꿨다(위 항목).
- `ReportUnresolved`: 콘솔 명령 이름에 넣은 값은 같은 코드 `UnresolvedName`에 "is a console command, not a setting; it does not take a value"로 알린다(진단 코드를 늘리지 않았다 — 고칠 곳이 "값의 대상 이름"으로 같다). 문맥마다 이미 보고한 이름은 다시 보고하지 않는다(반환은 새로 보고한 수). `HostSettings`는 보고 실패도 Error 로그만 남기고 시작을 이어 간다.
- `TakeDiagnostics`: 전부 옮기거나 하나도 옮기지 않고(실패하면 out을 되돌린다), 넘친 수(`Omitted`)도 out에 더한다(`ConfigDiagnostics::AddOmitted`). out이 문맥의 모음 자신이면 `InvalidArgument`다.
- CVR6 후속: 콘솔 안내 문구의 형식 — 지금 진단은 `error BootSealed render.backend: is a boot variable…`이고 스펙(9절)은 `render.backend is a boot variable…`이다. CVR6 콘솔이 스펙 형식으로 출력한다.
- CVR6 결정 항목: 설정 struct 필드의 콘솔 이름에 대한 콘솔 입력은 지금 `BootValueIgnored`(경고)이고 독립 설정은 `BootSealed`(거부)라 콘솔 경험이 갈린다. 필드 콘솔 이름에도 콘솔 직접 쓰기 거부를 걸지(`ConfigApply.cpp`의 필드 층 검사) CVR6에서 정한다.

**CVR5 구현(2026-11-19, `feature/cvar`)**
- `Config/CVarGroup.h`: `cvar::Group(name, 기본 등급)` → `GroupBuilder`(`Help`·`Category`·`Level(등급, {항목…})`·항목 없는 `Level(등급)`) → `CVarGroup`(`Get`·`Set`·`Clear`·`LevelCount`·`LevelAt`). 묶음 변수는 int32이고 늘 `UserSetting`, 허용 값은 정의된 등급뿐이다(검사 함수 `CheckGroupLevel` → `UndefinedLevel`). 정의는 `GroupDefinition`(공통 헤더 `VarDefinition`의 `HandleKind::Group` 위에 등급 테이블)이라 `Register`가 `const VarDefinition*`를 받는 길 그대로 묶음을 받는다(CVR1 리뷰 L5 — 공통 헤더는 종류 칸이다).
- 컴파일 오류: 항목 타입 불일치(`static_assert`), `BootCVar` 항목(4.3절 문구), 같은 등급 두 번(`CVarError_DuplicateLevel`), 한 등급에 같은 변수 두 번(`CVarError_DuplicateEntry`), 기본 등급 미정의(`CVarError_DefaultLevelUndefined`), 등급 9개 이상(`CVarError_TooManyLevels`), 항목 33개 이상(`static_assert`). 항목 변수 값의 범위·`Validate`는 항목이 다른 .cpp 변수를 가리킬 수 있어(상수로 읽을 수 없다) 컴파일 때 보지 않는다(아래 등록 검사). 자기 참조·순환·항목 겹침도 컴파일 때 보지 않고 `Register`가 거부한다(리뷰 반영).
- 등록: 묶음 변수는 다른 변수처럼 칸·대기 값을 받고, 등급 테이블(항목 코드 값의 콘솔 표기)을 묶음 상태로 둔다. 펼침은 다음 Sync다(값은 sync 지점에서만 바뀐다 — 등록은 `dirty`만 켠다. 그래서 묶음 등록 직후 다음 Sync 전까지는 묶음 등급 칸과 항목 값이 어긋나 보인다). 묶음의 묶음 순환·자기 참조·항목 겹침은 거부하고 Error `GroupConflict`를 남긴다(이 거부만 진단을 남긴다). 묶음과 항목 변수가 둘 다 등록되면 코드 프리셋 값을 항목 변수의 규칙으로 검사한다(맞지 않으면 (묶음, 등급, 항목)마다 Error 한 번 — 펼치지 않는다).
- Sync 2단계(`ResolveGroups` — 리뷰 반영으로 10절 2단계 그대로): 앞 Sync의 펼침을 빼고, 묶음을 위상 순서(부모 → 자식)로 펼친다. 묶음마다 그때까지의 펼침을 합친 입력으로 묶음 변수의 유효 등급(요청 등급)을 계산해 Quality 층 입력(Console 종류, 태그 = 묶음 이름, 출처 `quality.shadow@2`)을 만든다. 다 펼친 뒤 조합 검증(`ResolveQualityLevels`)이 낮추면 낮춘 등급으로 처음부터 다시 펼친다(앞 차례의 결과는 요청 등급이 같은 묶음에만 쓴다). 시작점은 늘 묶음 변수의 유효 등급이라 이력에 기대지 않는다. 규칙이 없으면 펼친 등급 = 요청 등급이고 한 번에 끝난다. `MaxGroupPasses`(8)번을 넘으면 마지막 결과와 Warning `GroupNoConverge`(같은 상태에 한 번 — 요청·펼친 등급의 서명으로 판정)다. 세대는 Sync 전 값과 비교하므로 반복 중 갔다 돌아온 칸은 오르지 않는다. 항목 변수가 아직 등록되지 않았으면 펼침이 그 이름의 대기 값이 된다(등록 때 받는다 — 보류). 펼침 입력은 등록 때 검사하지 않고(대기 값 이관의 일반 진단은 내지 않는다) 묶음 검사가 같은 키로 한 번 알린다.
- `Quality.json5`(branch `Quality`, `{"<묶음>": {"<등급>": {"<항목>": 값}}}`): 엔진·엔진 플랫폼·프로젝트·프로젝트 플랫폼 파일 층만 받고(그 밖은 `LayerNotAllowed`), 넣을 때는 모양만 본다(묶음은 늦게 등록될 수 있다). 등급 키는 정규 10진 표기만 받는다(`"+0"`·`"00"`은 넣을 때 `InvalidSetting`). 펼칠 때 가장 강한 파일의 값이 코드 값을 바꾼다. 항목 변수에 맞지 않는 값은 같은 (입력, 묶음, 등급, 항목)에 Error 한 번을 남기고 그 값만 건너뛴다(다음으로 강한 파일의 유효한 값, 없으면 코드 값 — 일반 층 규칙과 같다). 이 기록은 Sync가 살아 있는 입력의 것만 남긴다. 모르는 묶음(`UnresolvedName`)·정의되지 않은 등급(`UndefinedLevel`)·그 등급의 코드 항목이 아닌 이름(`InvalidSetting`)은 `ReportUnresolved`가 Warning으로 한 번씩 알린다.
- 조합 검증 연결: `ConfigContext::SetQualityValidation(규칙, 예산, 기기 특성)`(빌린다), `HostSettingsOptions::qualityRules`·`qualityBudgets`(호스트가 코드로 정한다 — `HostSettings`가 기기 특성과 함께 넘기고 `ApplyDeviceTraits` 때 프로필 적용과 무관하게 먼저 다시 넘긴다). 정의된 등급은 묶음 정의에서 오므로 `QualityGroupRule::levels`를 없애고 `QualityRequest::levels`(묶음 정의의 등급)로 옮겼다. 등록되지 않은 묶음의 규칙(`UnresolvedName`)·정의되지 않은 등급의 규칙(`UndefinedLevel`)은 `ReportUnresolved`가 Warning 한 번으로 알린다. 낮춘 등급은 묶음 변수에 쓰지 않고 펼칠 등급에만 쓴다. 결과는 `GetQualityLevels`(`QualityResolutionSet` — 요청·펼친 등급·사유·unmet·넘친 예산)와 낮춘 결과가 바뀔 때 Note `QualityLowered`(`quality.shadow@1 (requested 3, lowered: <사유>)`)다. Explain 표시는 CVR6이다.
- 대체: Config `ConsoleSettingFlags::QualityMember`·`NotQualityMember`를 없앴다(하위 호환 경로 없음). CF2 독립 콘솔 설정은 묶음 항목이 될 수 없다(항목은 CVar 핸들) — CVR7에서 CVar로 옮기면 항목이 될 수 있다. 기기 프로필은 묶음 변수(`quality.shadow`)를 그대로 콘솔 이름으로 쓴다(층 7 > 6 — VD4 순서 그대로).
- 등급 요구·비용을 어디서 정하는지(Config 6.1 CVR5 항목): 코드(호스트가 `QualityGroupRule`을 넘긴다)로 정했다. 기기 조건·예산은 기기 특성에 기대는 플랫폼별 조정이라 묶음 정의(consteval — 할당 없는 상수)에 넣기 어렵고, 데이터 파일 형식은 기기 프로필 조건과 함께 정할 일이라 미룬다(아래 후속).
- 후속: 규칙의 데이터 파일 형식(`Quality.json5`이나 기기 프로필에 둘지), `ScopedOverride`의 묶음 판(CVR3 범위와 함께), 묶음 Explain·`cvar.find` 표시(CVR6).

**CVR6 구현(2026-11-19, `feature/cvar`)**
- 명령: `Config/CVarCommand.h` — `cvar::Command<&Function>(name)` → `CommandBuilder`(`Help`·`Category`·`Cheat`) → `ConsoleCommand`(정의 `CommandDefinition` = 공통 헤더 `VarDefinition`의 `HandleKind::Command` + 매개변수 테이블 + 호출 함수). `Register`가 받고 Policy `cvar-registration` 대상이다. 출시 빌드의 `Cheat()` 명령은 이름·호출 함수를 버리고 등록되지 않는다. 명령이 객체(제어기 등)를 다뤄야 하면 `ConfigContext::BindCommand(command, target)`로 대상을 묶고 함수는 `CommandContext::Target<T>()`로 받는다(핸들은 정적이고 대상은 실행 중 객체라 묶음이 따로다). 인자는 공백으로 나눈 토큰을 매개변수마다 ReflectionText 단일 값 표기로 읽고, 마지막 `StringView` 매개변수는 줄의 나머지(비어도 된다)를 받는다. 게임 lane 입력은 넣을 때 인자를 검사한다. CF2 `ConsoleCommandDefinition`·인자 struct `<경로>=<값>` 방식은 없앴다(TraceControl `trace.*` 명령을 옮겼다 — `trace.enable cpu,gpu`·`trace.file <경로>`).
- 콘솔 도구: 15절 테이블 전부(`<이름>`·`?`·`<값>`·`reset`·`cvar.find`·`cvar.explain`·`cvar.dump [overrides]`·명령·자동완성). 다른 스레드 입력은 snapshot 이름 색인(`ConfigSnapshot` — 등록 뒤 다음 Sync가 게시하는 snapshot부터)으로 해석한다.
- 치트·복제: `cvar::CheatsEnabled`(`cheat.enabled`), `NetworkRole`·`SetNetworkRole`, `CheatsDisabled`·`ReplicatedOnClient`를 넣을 때(콘솔 입력·`Set({.layer = Console})`)와 Sync가 큐를 꺼낼 때 판정한다. `ExportReplicated`·`ImportReplicated`(서버 층).
- 덤프: `DumpConsoleValues(out, overridesOnly)` — 빈 문맥의 세션 층으로 다시 읽으면 같은 유효값이다(시험).
- 결정(CVR4 결정 항목): 설정 struct 필드의 콘솔 이름·필드 경로에 봉인 뒤 바로 쓰는 층(콘솔·코드·범위 임시 변경)으로 부팅 값(`RestartRequired`·`StartupOnly`)을 쓰면 독립 설정과 같이 넣을 때 `BootSealed`로 거부한다(Config 8절 개정 13). 콘솔 경험을 하나로 맞추고, Config 8절이 피하려던 것(기기 프로필 재적용의 거부 오류)은 파생 층이라 그대로 `BootValueIgnored`다. 설정 struct는 시작 전에 등록하므로 봉인 뒤 늦은 섹션 등록에 봉인 뒤 쓰기를 거르는 처리는 두지 않았다(독립 설정의 늦은 등록 처리와 다른 점 — 늦은 섹션 등록이 생기면 같은 규칙을 더한다).
- 넘긴 것: 리플렉션 struct·수학 타입 명령 인자(CU2 함수 리플렉션과 함께), 범위 값의 치트 판정(CVR3), 실제 복제 전송(넷 모듈), Release 구성의 컴파일 시점 제거 확인(19절 — 개정 18에서 확인했다: 바이너리 문자열 검색, 출시 빌드 Cheat 명령의 Bind/Unbind 무동작은 출시 치트 계약 시험이 덮는다), 객체 콘솔·`CheatSet`(CVR8).

**CVR6 리뷰 반영(개정 13)**
- `cvar.explain`은 이름 하나만 받고 설명만 쓴다(값 쓰기·명령 실행으로 새지 않는다).
- 다른 스레드 입구 `ConsoleInputPort`와 참조 계수 sink `ConsoleSink`(위 15절 구현 규칙).
- 적용 때 치트 판정은 큐 순서(13.1절). 콘솔 층 문서 입력도 입력 때·적용 때 치트·복제 판정을 받는다.
- `ExportReplicated`는 복제 변수 전부(13.2절).
- 명령 대상 묶음: `BindCommand`가 대상 타입 마커를 기록하고 `CommandContext::Target<T>()`가 확인한다(다르면 Fatal). `UnbindCommand(command, expectedTarget)`은 자기 대상일 때만 지운다. 묶기·풀기는 게임 lane 전용이고 다른 스레드면 Fatal이다(대상의 파괴는 게임 lane에서 해야 한다). 문맥은 묶인 대상보다 오래 살아야 하고, 묶인 대상이 남은 채 문맥을 파괴하면 Fatal이다(대상이 소멸 때 풀어야 한다 — TraceController가 그렇게 한다). 출시 빌드의 `Cheat()` 명령은 등록되지 않으므로 Bind·Unbind는 성공하는 무동작이다.
- float·double 값의 NaN·무한대는 모든 입력 경로(CVar·독립 콘솔 설정·설정 struct 필드의 콘솔 이름)가 같은 판정으로 거부한다(4.2절). 덤프의 출처 주석은 제어 문자를 escape한다.
- `cheat.enabled`는 `ConsoleReadOnly()`(13.1절). `GetNetworkRole`은 어느 스레드에서나 부른다.

**CVR7 구현(2026-11-19, `feature/cvar`)**
- `log.*`(LogHost): 15개 이름을 핸들로 옮겼다(`LogHost.h`의 `extern` 핸들 `LogModeVar` 등, 정의는 `LogHost.cpp`, `RegisterLogSettings`가 `Register`). 실행 중 셋은 `log.level`(`CVar<LogLevel>` — ADL `CVarEnumNames(LogLevel)` 테이블 `trace`…`fatal`, 입력은 enum 규칙대로 대소문자 무시), `log.levels`·`log.rate_limits`(`CVar<String>` + `.Validate(CheckLogLevelsSyntax)`·`.Validate(CheckLogRateLimitsSyntax)`)다. 나머지는 `BootCVar`다: `log.mode`(`LogHostMode` enum `default`·`async`·`sync`), `log.file.format`(`LogFileFormat` enum `text`·`jsonlines`), 두 레이아웃(`.Validate(CheckLogLayoutSyntax)`), 수 셋(`Range`), bool 셋, 문자열 둘. 이름 상수(`LogLevelSetting` 등)는 핸들의 `Name()`으로 바꿔 없앴다.
- `LogHost::Start(preset, settings, hostName)`은 `settings->Acquire()`를 묶어(`cvar::SnapshotBinding`) 핸들로 읽는다. 부팅 값을 읽으므로 settings는 봉인(`CompleteStartup`) 뒤여야 하고, 아니면 `InvalidArgument`다(9절 — 봉인 전 `BootCVar::Get`은 Fatal이므로 그 전에 거부한다). `Watch(settings)`는 `OnSynced`에 하나를 더하고, 부를 때마다 settings의 snapshot을 묶어 `Watcher` 셋(level·levels·rate_limits)으로 바뀐 것만 다시 적용한다. `Stop`이 뺀다.
- 문법 오류는 이제 설정 단계에서 거부된다(Logging L17·L18). LogHost의 적용 때 검사는 문법이 아니라 적용 실패(재정의 테이블 용량·해시 충돌·속도 제한 테이블 용량)를 Warning으로 알린다. 레이아웃 해석 실패의 Error·기본 레이아웃 대체는 방어로 남긴다(같은 문법 함수라 설정 단계를 지난 값에서는 생기지 않는다). **카테고리 목록은 닫혀 있지 않다**: 카테고리는 상태 없는 상수 객체이고 실행 중 등록 테이블이 없어서(Logging 6절), 아직 기록하지 않은 모듈의 접두사도 정당하다. 그래서 "모르는 카테고리"는 판정할 수 없고 진단하지 않는다(CVR7 행의 "모르는 카테고리는 적용 때 진단"을 이렇게 고쳤다 — 적용 때 진단하는 것은 적용 실패다).
- `trace.*`(TraceControl): 설정 struct `TraceCaptureSettings`의 콘솔 이름 필드 여섯을 핸들로 옮겼다(`trace.pool.max_bytes`·`trace.pool.warn_percent`·`trace.recent.bytes`·`trace.writer.period_ms`·`trace.stats.interval_pumps`는 `BootCVar`, `trace.snapshot.lock_timeout_ms`는 `CVar`). 필드의 `RestartRequired`는 `BootCVar`가 됐다(사용자 층은 받지 않던 것 그대로 — `UserSetting()` 없음). 음수를 0으로 보던 처리는 `Range(0, …)`로 거부로 바꿨다(백분율은 `0..100`). `TraceCaptureSettings`는 리플렉션이 없는 값 묶음으로 남고 `ReadTraceCaptureSettings(config)`가 봉인 뒤 snapshot에서 채운다(`MakeTraceSessionSettings`는 그대로). 채널 묶음 `TracePresets`(배열 값)는 설정 struct로 남는다(CVar는 배열 타입이 없다).
- 호스트(HostConfig): `HostSettings::Initialize`가 문맥을 프로세스 기본 문맥으로 정한다(6.2절 — 묶음 없는 스레드의 `Set`이 이 문맥에 간다). 등록 순서는 그대로다(`RegisterLogSettings` → `RegisterTraceSettings` → 기기 프로필 → 호스트 등록). Sandbox `EngineHost`는 `ReadTraceCaptureSettings`로 바꿨다.
- `RegisterConsoleSetting`·`ConsoleSettingDefinition`을 없애고 `RegisterDynamic`·`DynamicVarDefinition`으로 바꿨다(5절). 문맥이 정의를 소유하는 `VarDefinition`을 만들어 핸들 등록과 같은 단계(대기 값 넘기기 → 번호 → 즉시 게시)를 지난다. 범위 검사는 정의의 범위로 한다(검사 함수는 없다).
- `Subscribe`·`SubscribeSettings`·`Unsubscribe`·`ConfigChange`·`ConfigChangeCallback`·`ConfigSubscriptionId`를 없앴다(7.3절).
- 21절 끝의 규칙 변화를 함께 적었다.

**CVR7 리뷰 반영(개정 15)**
- 동적 변수 읽기의 타입 확인: snapshot 칸에 값 종류(`ValueKind`)를 두고 `ReadDynamic`이 모든 빌드에서 확인한다(다르면 fallback). `DynamicKind`로 종류를 묻는다(5절). 핸들의 `Get()`은 타입이 컴파일 때 정해지므로 확인하지 않는다(읽기 경로 비용 그대로).
- 동적 정의의 정수 범위: 정수가 아닌 범위 끝, 그 타입의 표현 범위(int32 `[-2^31, 2^31-1]`, int64 `[-2^63, 2^63)`)를 넘는 범위 끝은 `InvalidArgument`다(double → 정수 변환의 미정의 동작과 검사 값·설명 값 불일치를 없앤다).
- 프로세스 기본 문맥: 기본 문맥 경유 쓰기 계수와 파괴 쪽 대기(6.2절), 10.1절 테이블 행. **리뷰 결정과 다른 점**: 결정은 "해제 뒤 들어온 묶음 없는 쓰기는 `ShuttingDown`"이었지만, 파괴와 겹친 쓰기만 `ShuttingDown`이고 기본 문맥이 풀린 뒤 들어온 쓰기는 `NotFound`로 정했다(6.2절의 까닭 — 프로세스 전역 이력이 뒤 문맥의 결과를 바꾸지 않게). 파괴와 겹친 쓰기를 시험으로 결정적으로 만들려고 `config::detail::DefaultWriteProbe`(기본 문맥 경로의 관찰 지점 — 통로를 얻은 뒤·파괴가 기본 문맥을 푼 뒤, null이면 부르지 않는다)를 두었다.
- LogHost `Watch` 기준점: `Watcher` 기준은 `Start`가 읽은 snapshot이다. `Watch`는 그 뒤 바뀐 값을 바로 한 번 적용하고(Start와 Watch 사이 Sync의 변경을 잃지 않는다) `OnSynced`를 단다. 적용이 일시적으로 실패하면(LogSystem의 `Busy` — 출력 스레드 안 호출) 그 값의 `Watcher`를 잊어(`Watcher::Reset`) 다음 Sync에 다시 시도한다. 용량 같은 지속 실패는 Warning 한 번이고 다시 시도하지 않는다.

**CVR3 구현(2026-11-19, `feature/cvar`)**
- API: `cvar::CVarScopeId`(`rocks`에도 using), `SetOptions::scope`, `CVar<T>::Get(CVarScopeId)`, `ConfigContext::CreateScope`·`DestroyScope`, 진단 코드 `ScopeNotAllowed`, `ScopedOverride`의 `CVarGroup` 판. 범위 상태·snapshot 범위 테이블·사슬 탐색·재연결·스레드 규칙은 8절·10.1절 그대로다.
- Sync 1단계는 범위 쓰기를 층 입력 목록에 넣지 않고, 범위 값의 사본에 큐 순서로 적용해 게시가 성공하면 맞바꾼다(값은 sync 지점에서만, 실패 때는 그대로). 범위 생성·파괴만 있어도 다음 Sync가 새 테이블을 게시한다.
- 치트 판정(13.1절 — CVR6가 넘긴 것): 출처 층이 콘솔인 범위 쓰기는 그 범위의 치트 허용 상태로 받을 때·적용 때(큐 순서) 판정한다.
- World 연결(14.2절): `WorldDesc::settings`·`World::CVarScope()`, `Engine::CreateWorld`가 엔진 설정 문맥을 넘긴다. World 모듈이 Config 모듈에 의존한다.
- 넘긴 것: 로컬 플레이어·Viewport 범위의 엔진 연결(그 객체가 아직 없다 — API와 코드에서 만든 자식 범위 시험까지만 했다, 자리표시 객체는 만들지 않았다), 범위 값을 실행 중 콘솔 입력으로 쓰는 문법(지금은 코드의 `Set({.scope})`만 — 콘솔은 범위 값을 보이기만 한다), 범위 값의 복제(범위 값은 지역 값이다).

**CVR3 리뷰 반영(개정 17)**
- 범위 치트 판정은 Global 실효값 AND 범위 사슬 값이다(13.1절 — 범위는 좁히기만 한다, 서버 값을 범위로 뒤집지 못한다).
- 범위 지우기: 저장된 값의 출처 층보다 약한 층의 지우기는 무시하고, 콘솔 지우기는 콘솔 읽기 전용·치트 판정을 받을 때·적용 때 받는다(6.2절).
- 범위 적용 진단은 게시가 성공해야 남고 다시 시도 때 중복되지 않는다. 파괴된 범위·미등록 이름의 쓰기는 진단 없이 버린다(8절).
- 비용: 범위 상태는 범위마다 copy-on-write, snapshot 범위 테이블의 노드는 참조 계수로 공유하고 바뀐 노드만 새로 만든다. 범위만 바뀐 Sync는 Global 다시 합치기를 건너뛴다(8절).
- World: 범위 파괴 실패는 Warning + Debug assert, 수명 규칙과 범위가 남은 문맥 파괴 Fatal(14.2절). `World.h`는 `Config/CVarDefinition.h`와 `ConfigContext` 전방 선언만 쓴다.

**CVR1 이후 결정·후속 항목**
- `Register`는 타입을 지운 `const cvar::detail::VarDefinition*`만 받는다. CVR5 `CVarGroup`·CVR6 `ConsoleCommand`가 같은 경로로 오려면 종류(`HandleKind`)를 가진 공통 정의 헤더가 필요하다(지금 `VarDefinition`을 헤더로 쓰고 종류별 꼬리를 덧붙이는 모양).
- 플러그인(모듈)을 내릴 때의 처리가 스펙에 없다: 문맥이 핸들 정의 포인터를 쥐므로, 모듈 코드가 내려가면 포인터가 dangling이 된다. `Unregister` 또는 모듈 언로드 때 그 모듈 핸들을 문맥에서 빼는 규칙을 정해야 한다. [모듈 로더](../ModuleLoader/README.ko.md) MD16·MD22로 답했다(2026-11-20): 등록은 모듈의 `RegisterSettings`가 설정 확정 전에 하고, 핸들(지금은 문맥이 그 모듈 lease를 통째로)이 모듈 코드 수명 토큰을 잡으며, 실행 중 해제(ML6)는 모듈 `Shutdown`이 자기 핸들을 해제한 뒤에만 코드를 내린다. 핸들 단위 lease와 `Unregister`는 ML6에서 함께 정한다.
  - 같은 결정에 묶인 한계: 동적 변수(`RegisterDynamic`)의 번호는 문맥이 정의를 소유해도 프로세스 카운터에서 받고 다시 쓰지 않는다. 문맥을 되풀이해 만드는 경우(에디터의 Tryout 세션처럼 실행 중 문맥을 여러 번 만들고 없앤다)에는 번호가 단조로 늘고, snapshot의 조각 테이블이 그만큼 길어진다(빈 조각은 공유되지 않고 포인터 칸만 는다). 번호 재사용은 `Unregister`와 함께 정한다(지금 코드는 바꾸지 않는다).
- 핸들의 `Name()` 멤버가 클래스 범위에서 타입 `Name`을 가린다. CVR2 `Get()`의 Name 반환 타입은 `rocks::Name`으로 쓴다.
