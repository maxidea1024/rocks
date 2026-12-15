# ScriptRuntime 설계 — EI6 편집기 핫 리로드

## 32. 계획(EI6 — 개정 237)

[연동 목록](../SparksEngineIntegration.ko.md) 3절의 EI6은 "저장 → compile action → 실행 중 World 적용, R3 instance 재생성"이다(SE-B1, SE-O2 reload, SE-A3, SE-W5, SE-G10). 언어 의미는 SL 12.4절이 정본이고, VM 쪽(R1·R2 — 계획·판정·원자적 적용, 모듈 묶음, `ReloadExecutions`)은 [SparksReload](../SparksReload.ko.md) LC7이 끝냈다. EI6은 그 VM 적용을 엔진 쪽 상태(타입 revision·host 묶음·World Tick·편집기)와 맞추고, 적용할 revision을 만드는 길(compile action)과 받는 쪽(게임·Tryout의 session 소유자)을 잇는다.

### 32.1 지금 상태(2026-12-14 코드 확인)

- **VM(완료):**
  - `VmSession::PlanReload`·`ApplyReload`(한 쌍·모듈 묶음 — all-or-nothing), 롤백 주입(G5), `VmReloadReport`.
  - 쓰기 bit(새 기본값은 쓰지 않은 필드에만), 살아 있는 revision 8, Start 다시 부르기, Tick 중지 해제(VM 쪽).
  - 측정: 본문 reload 합계 Release 24–30 ms(목표 2 s — SparksReload 6절 LC7c3).
- **ScriptRuntime·ScriptSession(없음):**
  - `ScriptRuntime::AddModule`·`RegisterClasses`와 `ScriptSession::AddModule`만 있다. 모듈 교체·클래스 다시 등록·host 묶음 다시 풀기 경로가 없다.
  - 클래스 등록은 TypeRegistry 단위로 공유한다(`ScriptTypeShare` — 16장 20.3절). reload는 공유한 모든 runtime에 같이 닿아야 한다.
  - Tick: VM Tick 중지가 풀려도 World 외부 Tick은 멈춘 채다(12장 b2d "남은 것" — `RestoreExternalTicks` 전까지의 계약). `@tick` 설정은 OnStart 때 한 번 등록한다(SE-W5).
- **ObjectRuntime(있음 — TR1·TR2):** `TypeRegistry::RegisterRevision`·`CollectRetired`, `ObjectRegistry::ReplaceRevision`, `TypeLease::IsCurrent`. host 연결(TR3 — reload 경계 적용·undo 정리·교체 알림)은 EI6 몫이다(TypeRevision 개정 3 표).
- **컴파일(일부):** `sparks build --out <폴더> <경로>...`(SparksTools 7.1절)가 `.sparkc`를 쓴다(바뀐 모듈만, 파일마다 원자적). `Programs/Rocks.Build`에는 Sparks action이 없다(SE-B1). 개발 빌드의 ID 발급은 `sparks ids`(7.2절)다.
- **session 소유자(없음):** ScriptSession을 만들고 bridge(`ScriptAssets`·`ScriptAudio`·`ScriptInput`·`ScriptPrefab`)를 설치하고 모듈을 더하는 게임·Tryout 쪽 객체가 없다. bridge 모듈은 "ScriptSession 소유자가 만든다"고만 적혀 있다(26장 30.1절 f-D6). 지금 session은 시험만 만든다.
- **Tryout(있음 — Strata):** `EditorBackend` `TryoutSession`이 Engine·`GameInstanceClient`를 만들어 World를 띄운다(ST10a–c Play·Stop·Pause). 스크립트 session은 없다.

### 32.2 하위 단계(EI6-D1)

| 하위 단계 | 내용 | 선행 |
|---|---|---|
| EI6a R1 본문 교체 | `ScriptSession::Reload(modules)`: 새 revision 링크(host 묶음 다시 풀기), reload 경계(프레임 끝 정리 뒤)에서 VM 적용, 공유 등록의 모든 runtime에 적용, 클래스 함수표(가상 호출·hook 대상)를 새 revision으로, Tick 중지 해제의 World 쪽(`RestoreExternalTicks`), 보고 | 없음(VM LC7) |
| EI6b R2 제자리 migration | 스크립트 필드·`on`·기본값 변경: 클래스 TypeSchema 새 revision(`RegisterRevision`), instance의 revision 교체(`ReplaceRevision` — GC cycle 뒤 경계), 기본값 레코드 재합성, `@tick` 변경의 `TickSettings` 재등록(SE-W5), 끝에 `CollectRetired`. 사전·schema 변경(EI5 몫 R2)은 그것을 쓰는 모듈 재컴파일로 같은 경로 | TR3 host 연결 |
| EI6c R3 instance 재생성 | 기반 클래스·`let` component 구성·struct 배치 변경: FieldId별 값 보관 → Disable·Destroy·Detach → 새 클래스로 재생성(Prefab 3.2절 subobject 표, 고아 override 보존) → 값 덮기 → Awake·Enable, Actor graph 한 묶음, instance 단위 격리, 편집 World 배치 instance 포함 | Prefab PF3(있음), EI6b |
| EI6d compile action | Rocks.Build의 Sparks compile action(SE-B1): 프로젝트 패키지의 `.spark` → 중간 폴더 `.sparkc`와 프로그램 목록(모듈 순서·content hash), 입력은 엔진 `.sparkbind.json`·사전(EI5h 내보내기)·ID manifest, 개발 빌드 ID 발급, 바뀐 모듈만 | `sparks build`(있음) |
| EI6e session 소유자 | 게임·Tryout 계층의 스크립트 session 소유 객체: 프로그램 목록 적재, bridge 설치(확장 목록), World 바깥 계층 창(`SubsystemKeyOf<ScriptSession>`), travel·종료 순서(11장 14절 계약) | EI6d(프로그램 목록 형식) |
| EI6f 편집기 연결 | 저장 감지 → compile action → 실행 중인 모든 World(Tryout·편집 World)에 Reload, 요약 표시(SL 12.4 "편집기 표시"), 교체 객체의 undo 기록 정리·Inspector 알림(TR3), "Tryout 재시작" 안내(엔진 C++·패키지 의존 graph 변경) | EI6a–e, Strata(Strata 세션과 맞춘다) |

- **순서 근거(EI6-D2):** 핵심 의미(R1→R2→R3)를 먼저 엔진 쪽에서 끝낸다. 시험은 지금처럼 시험이 만든 session과 bytecode로 한다(VM conformance와 같은 결정적 경로). compile action·session 소유자·편집기 연결은 그 위의 배관이라 의미가 굳은 뒤 붙인다. R1을 R2와 나누는 까닭은 R1이 TypeSchema를 바꾸지 않아(필드 배치 그대로) 타입 revision 없이 끝나기 때문이다. 그래서 host 묶음 다시 풀기·경계·공유 runtime 적용을 TR3 없이 먼저 굳힌다.
- **적용 경계(EI6-D3):** reload는 World 프레임 끝 정리 뒤(SL 5.4절 순서 7)에 적용한다. 요청은 언제든 받고(대기 한 칸 — 새 요청이 앞 요청을 덮는다: 모듈 묶음은 늘 "지금 원문 전체"의 결과다), ScriptWorldSubsystem의 프레임 끝 단계가 적용한다. 묶인 World가 없는 session(travel 사이)은 다음 BindWorld 전에 적용한다. 디버거 정지 중이면 재개 뒤 첫 경계다(EI7 디버거가 생길 때 — 지금은 정지가 없다).
- **원자성(EI6-D4):** 엔진 쪽 준비(새 revision 링크·host 묶음·TypeSchema revision·기본값 재합성)를 VM `PlanReload` 전에 모두 만들고, 하나라도 실패하면 아무것도 적용하지 않는다(만든 것을 놓고 이전 revision 유지 — 원인 Error와 보고). VM 적용이 실패하면(할당 실패·롤백) 엔진 쪽 준비도 놓는다. 공유 등록의 여러 runtime은 한 요청의 계획을 모두 세운 뒤 적용한다(하나라도 계획 실패면 전부 그대로).
- **보고(EI6-D5):** `ScriptReloadReport` — VM `VmReloadReport` 합계와 엔진 쪽(교체한 타입 revision 수·`ReplaceRevision` 객체 수·재등록한 Tick·재생성·격리 instance). 성공·실패마다 Info·Error 한 줄을 남기고(편집기 표시는 EI6f가 이 값을 쓴다), 실패면 "previous revision kept" 문구를 넣는다.
- **범위 밖:** R4 복제 schema(EI7 네트워크), 출시 빌드(reload 없음 — SL 12.4), 디버거 정지 경계(EI7), 외부 모듈 서명(EI9).

### 32.3 시험 방침

- 단계마다 ScriptWorld 시험(실제 World·session·bytecode 두 revision)으로 R 등급 행을 확인한다: 본문 교체 뒤 새 handler 실행, 대기 실행의 Keep·Cancel, 필드 이동·기본값·손실, Tick 재등록, 재생성 뒤 값·subobject·hook 순서, 판정 실패의 이전 revision 유지.
- 할당 실패 전수(실패 주입 allocator — 기존 ScriptWorld 시험 방식)와 VM G5 롤백 주입을 엔진 쪽 준비까지 넓힌다(EI6a에서 주입 지점 설계).
- 공유 등록 runtime 둘(두 World)에서 한 요청이 둘 다에 같은 revision으로 닿는지 본다.

### 32.4 EI6a 상세 — R1 본문 교체(개정 238)

2026-12-14 코드 확인:

- 수명 hook·Tick은 instance로 VM에 들어간다(`RunLifecycleHook` — VM이 instance의 revision으로 푼다). 클래스 기록이 모듈을 쓰는 곳은 attach(`AttachInstance(…, *record.module, record.classIndex, …)`) 하나다.
- `ScriptRuntime::AddModule`은 host 클래스 ID(`AddScriptClasses`) → `LinkModule` → `LinkImports(새 모듈, 지금 모듈들)` → VM `AddModule` 순이고, 실패하면 host 묶음·클래스 ID를 잘라 되돌린다.
- 이벤트 기록의 key 글자와 struct 등록 이름은 bytecode 문자열을 빌린다. `ScriptSession::AddModule`의 계약이 "bytecode는 session보다 오래 산다"이다.
- 공유 객체(`ScriptTypeShare`)는 같은 경로·다른 contentHash 합류를 InvalidArgument로 거부한다(16장 g2-D4 — "runtime 사이 revision은 EI6 과제").
- Tick: VM Tick 중지는 상태 변경 목록(`TakeStateChanges`)으로 ScriptWorld 관찰자(`OnTicksStopped`)에 닿는다. 풀림 쪽 알림은 없다.

결정:

- **a-D1 runtime API:** `ScriptRuntime::ReloadModules(Span<const sparks::BytecodeModule* const> modules, sparks::VmReloadExecutions executions, StringBuilderBase& reason): Result<ScriptReloadReport>`.
  - `modules`는 새 프로그램의 모듈 전체다. 경로 집합이 지금 모듈과 같아야 한다(추가·삭제는 InvalidArgument "the module list changed" — EI6b).
  - 묶음은 contentHash가 다른 모듈과, 그것을 함수 import로 (전이적으로) 부르는 지금 모듈이다(VM LC7c2b 규칙 — 묶음 밖 모듈이 묶음의 옛 revision을 import하면 VM 계획이 거부하므로 host가 미리 넣는다). 묶음이 비면 할 일 없이 성공이다(보고 0).
  - VM 실행 중·수명 진입 안은 WrongContext다.
- **a-D2 R1 판정(`RegistrationMatches(old, fresh)`):** 묶음 모듈마다 interfaceHash가 같고, 클래스·struct 목록(이름·TypeId 순서)이 같고, 클래스 `$init`·struct 기본값 함수의 bodyHash가 같아야 한다. 어긋나면 Unsupported와 reason "'<경로>' changes its interface or defaults; it needs an R2 reload (EI6b)". 이 판정은 TypeSchema·캡처·이벤트 기록이 그대로임을 보장한다(필드·이벤트·subobject·`@tick`·기본값이 모두 interface 또는 `$init`에 있다).
- **a-D3 공유 합류 키:** 공유 객체의 모듈 합류 조건을 "같은 경로·같은 contentHash"에서 "같은 경로·`RegistrationMatches`"로 바꾼다. 등록(TypeSchema·캡처)이 같으면 본문만 다른 runtime도 합류한다 — 공유 runtime은 소유자가 같은 요청으로 모두 reload한다(EI6e). 모듈 항목은 contentHash 대신 비교용 bytecode(처음 제공 모듈)를 가리킨다.
- **a-D4 적용 순서(원자적 — EI6-D4):**
  1. 판정(a-D1·a-D2) → 묶음 모듈마다 새 `VmLinkedModule`(`AddScriptClasses`는 같은 클래스 ID라 건너뛴다) → `LinkModule` → `LinkImports(새 revision들, 묶음 밖 지금 모듈들)`.
  2. VM `PlanReload(쌍들, executions)` → `ApplyReload`.
  3. 확정: 클래스 기록의 `module`·`classIndex`를 새 revision의 같은 이름 클래스로 바꾸고, runtime 모듈 표에 새 revision을 넣는다(지금 모듈 = 경로마다 최신).
  - 1·2의 실패는 host 묶음을 잘라 되돌리고 새 객체를 놓는다(이전 revision 유지). VM 적용 실패는 VM이 그대로 둔다(LC7b).
- **a-D5 옛 revision 수명:** 옛 `VmLinkedModule`은 VM이 참조하는 동안(`References` — 정지 실행·import 폐포) 둔다. reload마다 끝에, 그리고 프레임 끝(`NotifyFrameEnd`)에 참조가 없어진 옛 revision을 놓는다. host 묶음 표는 자르지 않는다(번호가 계속 쓰인다 — 묶음 수는 reload 횟수에 비례해 늘고 runtime 끝에 놓인다, 한계로 적는다). bytecode는 계약대로 호출자가 session 끝까지 둔다.
- **a-D6 session 요청·경계(EI6-D3):** `ScriptSession::RequestReload(modules, executions)`는 요청 한 칸에 둔다(앞 요청을 덮는다). 묶인 World가 있으면 ScriptWorldSubsystem의 프레임 끝 단계(정리 뒤)가 `ApplyPendingReload()`를 부르고, 없으면 다음 `BindWorld`가 묶기 전에 부른다. 성공하면 session 모듈 목록(다시 묶기용)을 새 bytecode로 바꾼다. 결과는 `LastReloadReport()`와 관찰자(`SetReloadObserver(fn, context)` — EI6f 표시)로 알린다.
- **a-D7 Tick 되돌리기:** VM `ApplyReload`가 Tick 중지를 푼 instance를 상태 변경 목록에 넣고(VM — 지금은 중지 때만 넣는다), 관찰자는 VM 상태가 `Normal`이면 World 외부 Tick 막음을 푼다(`RestoreExternalTicks` — 12장 b2d 계약의 끝). 막음 방식은 b2d 구현을 따른다(저장 값을 바꾸지 않는 막음을 푼다).
- **a-D8 보고·로그(EI6-D5):** `ScriptReloadReport{modules(묶음 수), vm(VmReloadReport), released(놓은 옛 revision 수)}`. 성공은 Info 한 줄(묶음·instance·취소·다시 시작한 Start·Tick 수), 실패는 Error 한 줄(오류 이름·reason·"previous revision kept")이다.
- **a-D9 나눔:** EI6a1은 runtime(a-D1–a-D5, a-D8 runtime 몫 — ScriptRuntime 시험), EI6a2는 session·World(a-D6·a-D7 — ScriptWorld 시험)다.
- **시험(EI6a1 — ScriptRuntime):** 본문을 바꾼 revision으로 reload 뒤 함수 결과가 바뀌고 필드 값은 그대로, 묶음에 import 폐포가 들어감(바뀌지 않은 importer도 새 revision), 바뀐 것 없는 요청은 0, 필드 추가·`$init` 변경은 Unsupported와 이전 revision 유지(함수 결과 그대로), 모듈 목록 변경 InvalidArgument, Keep·Cancel의 정지 실행, 공유 runtime 둘에 차례로 reload(합류 키 — 본문만 다른 모듈 합류), 할당 실패 전수(이전 revision 그대로·누수 없음), 참조 없는 옛 revision 놓기.
- **시험(EI6a2 — ScriptWorld):** World에서 요청 → 프레임 끝 적용(그 프레임 Tick은 옛 본문, 다음 프레임 새 본문), 묶이지 않은 session은 BindWorld에서 적용, fault로 멈춘 Tick이 reload 뒤 World에서 다시 돈다, 관찰자·보고·로그.

### 32.5 EI6a1 구현 기록(개정 239)

- **API:** `ScriptRuntime::ReloadModules(modules, executions, reason): Result<ScriptReloadReport>`(a-D1)와 `RetiredModules()`(쥔 옛 revision 수 — 진단·시험)를 더했다. 구현은 `Private/ScriptReload.cpp`다.
- **a-D1 정정 — 묶음 판정:** "contentHash가 다른 모듈"은 모자라다. 원문이 같아도 다른 모듈의 상수를 접은 본문은 바뀐다(SparksBytecode 6.2절 재컴파일 범위). 객체 포인터로 가르는 것도 안 된다: 새 컴파일은 바뀌지 않은 모듈도 새 객체로 낸다. 그래서 "바뀐 bytecode"는 이렇게 정한다(`ReloadBytecodeChanged`).
  - 같은 객체면 바뀌지 않았다.
  - 다른 객체면 contentHash가 다르거나, 함수 수가 다르거나, 같은 번호 함수의 이름·bodyHash가 다를 때 바뀌었다.
  - 그 뒤 함수 import 폐포(`<경로>:` 참조)를 더하는 것은 계획대로다. SparksTestHost `reload`의 묶음(원문 hash + 재컴파일 범위 + import 폐포)과 같은 결과다.
- **a-D2 구현 — 등록 서명:** `RegistrationMatches`는 바이트 서명 비교로 구현했다(`detail::RegistrationSignature`). 서명에 들어가는 것:
  - interfaceHash.
  - 클래스마다 TypeId, hook 수, hook 모양(종류·tickFlags·phase·reentry·interval·priority — handler 번호는 넣지 않는다, VM LC7b가 다시 푼다), `$init` bodyHash.
  - 선언 타입마다 TypeId, 종류, 기본값 함수 bodyHash.
- **a-D3 구현:** `ScriptSharedModule`의 contentHash·interfaceHash를 `signature`(처음 제공 모듈의 서명)로 바꿨다.
  - 합류 거부 reason은 "another runtime on the shared type registry loaded a build of it with other declarations or defaults"다.
  - 16장 20.5절의 "셋이 모두 같으면 합류" 규칙은 이것으로 대체됐다.
  - `ScriptWorld_ShareRefusesOtherBuild`의 다른 빌드는 본문 대신 Trace 기본값이 다르다(본문만 다르면 이제 합류한다).
- **a-D5 구현 — 초기값 캡처:** 옮긴 클래스 기록의 캡처(`initial.module`·`classIndex`)는 새 revision을 가리키게 바꾼다. VM `AttachInstance`는 캡처의 revision이 attach 모듈과 같아야 받는다.
  - R1은 배치와 `$init` 본문이 같다. 필드 초기값은 상수식만 받으므로(컴파일러 진단 "A field's initial value must be a constant expression") 캡처 값도 같다. 다시 캡처하지 않는다.
  - component 초안은 옛 revision의 Type 참조 번호를 쥔다. 그래서 초안이 있는 기록은 그 revision을 계속 쥔다(`ReleaseRetired`의 보류 조건).
  - trace recorder의 모듈 표는 놓는 revision 항목을 지운다(`ScriptTraceRecorder::ForgetModule` — 같은 주소의 새 모듈이 옛 함수 번호를 받지 않게).
- **a-D4·a-D8:** 계획대로다. VM 적용 뒤의 확정 단계는 할당하지 않는다(`retired_`를 미리 예약한다). 실패는 Error 로그 "Sparks reload rejected ({오류}): {reason}; previous revision kept"이고, 성공은 Info "Sparks reload applied: N modules, N instances, N cancelled executions, N restarted starts"다.
- **시험(ScriptRuntime `ScriptReload_*` 5개):**
  - `BodyChangeKeepsFields`:
    - 같은 객체·같은 원문을 다시 컴파일한 요청은 0이다.
    - Lib 본문 변경이면 Lib와 Main(import하는 쪽) 2개가 묶음이고, 필드 값은 그대로이며 새 Step이 쓰인다.
    - Main 본문만 바꾸면 1개다.
    - reload 뒤 새 객체도 새 revision으로 생성된다.
  - `RefusesOtherChanges`:
    - 필드 추가와 기본값 변경은 Unsupported이고 이전 revision이 그대로 돈다.
    - 모듈 수 변경·같은 경로 반복은 InvalidArgument다.
    - 거부 뒤에도 R1은 되고, 로그를 남긴다.
  - `KeepAndCancelExecutions`:
    - Keep: 정지 실행이 옛 Step으로 끝나고, 옛 revision 2개를 쥐었다가 프레임 끝에 놓는다.
    - Cancel: import로 바뀐 함수를 부르는 실행을 취소한다.
  - `SharedRuntimesJoin`: 본문만 다른 빌드는 합류하고, 필드가 다른 빌드는 거부된다. 두 runtime이 각자 reload한다.
  - `AllocationFailures`: n번째 할당 실패(37곳)마다 OutOfMemory이고, 이전 revision 그대로이며, 쥔 옛 revision이 없다.
  - 시험 도구 `Compiled::BuildPair`·`Module(index)`(모듈 둘 컴파일)를 더했다.
- 결과: ScriptReload 5, Script 316(ScriptWorld_Share 5 포함) 통과.
- 다음: EI6a2(session 요청·프레임 끝 경계·Tick 되돌리기 — a-D6·a-D7).

### 32.6 EI6a2 구현 기록(개정 240)

- **a-D6 session API:** `ScriptSession`에 다음을 더했다(구현은 `Private/ScriptSessionReload.cpp`).
  - `RequestReload(modules, executions)`: 요청 한 칸이다. 빈 목록·null 모듈은 InvalidArgument다(Error 로그). 앞 요청을 덮는다.
  - `ReloadPending()`.
  - `ApplyPendingReload()`.
  - `LastReload()`(`ScriptSessionReload{error, report, reason}`).
  - `SetReloadObserver(fn, context)`.
- **적용 지점:**
  - 묶였으면 `ScriptWorldSubsystem::RunFrameEnd`가 `NotifyFrameEnd` 뒤에 적용한다. 그 프레임의 Tick은 옛 본문, 다음 프레임부터 새 본문이다.
  - 묶이지 않았으면 `BindWorld`가 묶기 전에 적용한다.
    - runtime이 없으면 목록만 바꾼다. 보고 modules는 바꾼 칸 수이고, 묶기가 새 bytecode를 등록한다.
    - travel로 runtime이 남았으면 runtime이 reload한다.
  - 적용하든 거부하든 요청은 비운다. 같은 거부를 매 프레임 되풀이하지 않는다.
- **경로 맞춤:**
  - session이 요청을 지금 목록의 경로 순서로 맞춘다. 경로 집합이 다르면 InvalidArgument("the module list changed …")와 Error 로그다.
  - runtime에는 등록한 앞부분(`registered_`)만 넘긴다. 묶이지 않은 동안 더한 뒷부분은 다음 묶기가 새 bytecode로 등록한다.
  - 성공하면 session 목록을 새 bytecode로 바꾼다(다시 묶기용).
- **a-D7 Tick 되살리기:**
  - VM: `ApplyReload`가 Tick 중지를 푼 instance를 상태 변화로 기록한다(`NoteStateChange`). 그래서 `TakeStateChanges`는 이제 중지·격리와 풀림을 함께 담는다. 지금 상태는 `StateOf`로 본다.
  - ScriptRuntime: Tick 관찰자를 `TickStateObserver(user, handle, stopped)`·`SetTickStateObserver`로 넓혔다(`NotifyTickStates`).
    - stopped는 알릴 때의 VM 상태이고, 뗀 instance는 멈춤으로 알린다.
    - 넘친 기록의 전체 훑기는 모든 instance를 상태와 함께 알린다.
    - `ReloadModules`가 끝에 한 번 알린다.
  - World: `RestoreExternalTicks(object)`를 더했다(StopExternalTicks의 표지를 지우고 Tick을 다시 등록한다). `ScriptSession::OnTickState`·`ScriptWorldSubsystem::OnTickState`가 Stop·Restore를 고른다(service는 할 일 없음 그대로).
  - 12장 b2d의 "풀림은 기록하지 않는다"는 reload에 한해 바뀌었다.
- **시험(ScriptWorld `ScriptWorld_Reload*` 4개):**
  - `AppliesAtFrameEnd`: 요청 프레임은 옛 본문(2), 다음 프레임은 새 본문(12)이다. 관찰자·LastReload는 한 번이고 경고가 없다.
  - `RestoresStoppedTicks`: Tick fault로 등록이 빠진 Walker가 reload 뒤 다시 등록되고 새 본문으로 돈다.
  - `ReloadBeforeBind`: 묶기 전 요청은 BindWorld가 적용하고, 새 bytecode로 등록된다.
  - `RefusalKeepsRevision`:
    - 기본값 변경은 Unsupported(reason·관찰자·Error 로그)이고 옛 본문이 계속 돈다. 요청은 되풀이하지 않는다.
    - 빈 요청은 InvalidArgument다.
    - 같은 경로 반복은 모듈 목록 변경이다.
- 결과: ScriptWorld_Reload 4, Script 321, Sparks 417 통과.
- EI6a 끝. 다음: EI6b(R2 — 필드·클래스 변경, TypeSchema revision·TR3).

### 32.7 EI6b 상세 — R2 제자리 migration(개정 241)

2026-12-14 코드 확인:

- VM R2(LC7b)는 끝났다: 필드 대응·쓰기 bit 기본값·유지 자원·`on` 다시 잇기, 새 클래스 추가, instance 없는 클래스 삭제. instance가 있는 클래스의 삭제·기반 변경은 R3라 계획이 거부한다.
- 클래스 등록(`ScriptClassOps::Register`)은 기록(`ScriptClassRecord`)·TypeSchema·RuntimeTypeOps를 만들어 `TypeRegistry::Register`에 넘긴다. 함수표 context는 클래스 기록·필드 기록이지만 실제 대상은 **공유 번호로 찾는다**: `runtime.shared_[shared]`의 기록, 필드는 그 기록의 `scriptFields[index]`(16장 g2-D3). 그래서 번호 표의 기록만 바꾸면 옛 revision 함수표도 새 기록으로 간다. 다만 필드는 번호(index)로 찾으므로 필드가 더해지거나 빠지면 옛 함수표가 다른 필드를 가리킨다.
- `TypeRegistry::RegisterRevision`(TR1)은 바로 게시한다(현재 revision이 바뀌고 옛것은 retired). `ObjectRegistry::ReplaceRevision`(TR2)은 객체 하나씩 바꾸고 Borrow·GC cycle·대기 통지 중이면 Busy, 통지 재매김에 할당한다.
- ObjectRegistry에는 GC cycle 진행을 묻는 공개 조회가 없고, VM에는 모듈 제거가 없다.

결정:

- **b-D1 나눔:** R2는 엔진 쪽 갈래가 많아 여섯으로 나눈다. 각 단계는 자기 범위 밖 변경을 Unsupported와 reason(어느 단계가 받는지)으로 거부한다(이전 revision 유지).

  | 단계 | 내용 |
  |---|---|
  | EI6b1 | 핵심: 바뀐 클래스의 TypeSchema revision, instance 교체, 기록 교체, 캡처·기본값 재합성, 클래스 추가·instance 없는 삭제, TR3 회수 |
  | EI6b2 | 수명 hook·`@tick` 변경 — 살아 있는 객체의 World 외부 hook·Tick 재등록(SE-W5) |
  | EI6b3 | 노출 이벤트 변경 — 이벤트 함수표 revision, instance 이벤트 블록을 이벤트 FieldId로 옮김 |
  | EI6b4 | Sparks enum·struct 선언 변경 — TypeRegistry revision을 enum·struct로 넓힘(TR-D2 확장), 엔진 값 migration |
  | EI6b5 | 공유 등록 R2 — 같은 모듈을 넣은 모든 runtime을 한 요청으로(ScriptTypeShare 단위 계획·적용) |
  | EI6b6 | 모듈 목록 변경 — 모듈 추가(링크·등록), 제거(VM 모듈 제거 — 클래스 instance가 없을 때) |

  소유 component(`let`)·subobject 표 변경은 엔진 배치가 바뀌어 R3(EI6c)이다. 편집기 쪽 TR3(교체 객체의 undo 기록 정리·Inspector 알림)는 EI6f다.
- **b-D2 판정(EI6b1):** 묶음 모듈의 클래스마다 옛 기록과 새 bytecode를 견준다.
  - 클래스 서명(a-D2의 클래스 부분)이 같고 기반 사슬이 바뀌지 않았으면 R1이다(기록의 module·classIndex만 옮긴다).
  - 다르면 R2 클래스다. 같은 runtime의 Sparks 파생(기반 사슬에 R2 클래스가 있다)도 R2다(파생 schema가 상속 필드를 싣는다 — TR-D7).
  - 범위 밖 변경은 거부한다: hook 모양 변경(b2), 노출 이벤트 목록 변경(b3), 소유 component·subobject 표 변경(R3), 선언 enum·struct 변경(b4), 모듈 제공 runtime이 둘 이상(b5), 모듈 목록 변경(b6, a-D1 그대로).
  - 새 클래스는 추가(등록), 없어진 클래스는 instance가 없을 때만 삭제다(있으면 VM 계획이 R3로 거부).
- **b-D3 필드 dispatch를 FieldId로:** 객체 밖 필드 연산(`FieldFor`)은 번호 칸의 FieldId가 연산의 FieldId와 같은지 보고, 다르면 FieldId로 찾는다. 없으면(삭제된 필드) NotFound다(원인 로그 — 옛 revision 객체가 지운 필드를 묻는 경우). 이렇게 하면 instance 교체가 늦어진 객체(b-D6)도 VM이 옮긴 저장소를 맞게 읽는다. 클래스 단위 연산(수명·attach·release·기본값)은 지금처럼 공유 번호의 현재 기록이다.
- **b-D4 준비(아무것도 바꾸지 않는다):** a-D4 1단계에 더해 R2 클래스마다 새 기록·TypeSchema·RuntimeTypeOps를 만든다(`Register`의 본문을 "revision 준비" 모드로 쓴다 — 기반은 같은 묶음의 새 기록을 먼저 만들어 그 schema를 쓴다). 엔진 배치 같음(`HasSameObjectLayout`이 보는 것 — 크기·정렬·native·flag·subobject·구현 표, 객체 안 필드)을 미리 견주고 다르면 R3로 거부한다. 새 클래스 기록도 여기서 만든다. 그 뒤 VM `PlanReload`.
- **b-D5 적용 순서:**
  1. R2 클래스마다 기반부터 `RegisterRevision`. 새 클래스는 `Register`. 실패하면 앞서 바꾼 클래스를 옛 schema·ops로 다시 `RegisterRevision`해 되돌린다(내용이 옛것과 같은 다음 revision — 옛 revision 객체는 그대로 돈다). 그다음 reload 전체를 거부한다.
  2. VM `ApplyReload`. 실패하면 1의 되돌리기를 하고 거부한다.
  3. 기록 교체(실패하지 않는다 — 예약해 둔다): 공유 번호 표·`classes_`·instance 상태의 기록·`dirty` 크기(chainFields)를 새 기록으로 바꾼다. 클래스 기록의 module·classIndex도 옮긴다(R1 클래스).
  4. 캡처를 새 revision으로 다시 만든다(`CaptureInitialValues` — 배치가 바뀌었다). NeedsInit이나 실패면 captured 거짓과 Warning이다(attach가 `$init`을 돌린다).
  5. instance 교체: 붙은 instance마다 `ReplaceRevision(handle, 새 lease)`. Busy·할당 실패면 그 객체를 교체 대기 목록에 두고 Warning이다. 프레임 끝(`NotifyFrameEnd`)마다 다시 시도한다. 기다리는 동안도 b-D3 덕에 맞게 돈다.
  6. 없어진 클래스의 `Unregister`, `ProbeDefaults`(새 revision 레코드 대조 — 어긋나면 Error 로그, 이미 적용했으므로 되돌리지 않는다), `CollectRetired`.
- **b-D6 옛 기록 수명:** 옛 revision의 함수표 context가 옛 기록·필드 기록을 가리킨다. 그래서 옛 기록은 그 revision이 TypeRegistry에서 회수될 때까지 둔다(`retiredClasses_`). 회수 확인용으로 `TypeRegistry::HasRevision(TypeId, uint32 revision) const`를 더한다(현재 또는 아직 회수되지 않은 retired). reload 끝과 프레임 끝에 `CollectRetired` 뒤 회수된 revision의 옛 기록을 놓는다(캡처도 놓는다).
- **b-D7 보고:** `ScriptReloadReport`에 다음을 더한다. 로그 한 줄에도 싣는다.
  - `typeRevisions`(새 revision 수).
  - `addedClasses`·`removedClasses`.
  - `replacedObjects`, `pendingReplacements`(교체 대기 수).
- **시험(EI6b1 — ScriptRuntime):**
  - 필드 추가·삭제·기본값 변경으로 reload하면 다음을 본다.
    - 새 schema가 보인다(경로 읽기·쓰기가 새 필드에 닿는다).
    - 옛 필드 값은 그대로이고 쓰지 않은 필드는 새 기본값이다.
    - 새 객체는 새 revision이고 옛 revision은 회수된다(`TypeRegistry` Stats).
  - Sparks 파생 사슬: 기반 필드 추가가 파생도 revision으로 만든다.
  - 클래스 추가·instance 없는 삭제.
  - 범위 밖 변경은 Unsupported와 해당 단계 이름이다.
  - Borrow 중 객체: 교체 대기 뒤 다음 프레임 끝에 교체되고, 그동안 필드 읽기가 맞다.
  - 되돌리기: 등록 실패·VM 실패 뒤 이전 revision이 돌고 새 객체도 옛 schema다.
  - 할당 실패 전수.

### 32.8 EI6b1 구현 — R2 핵심(개정 242)

2026-12-14 구현. 32.7절 결정대로이고, 구현하며 바꾼 것은 "결정 변경"에 적는다.

- **흐름(`ScriptRuntime::ReloadModules` → `ReloadClasses` — `ScriptReloadClasses.cpp`):**
  - 묶음 모듈 중 등록 서명이 다른 모듈이 R2다. 선언 enum·struct 서명이 다르면 먼저 EI6b4로 거부한다.
  - 준비(b-D4): 모듈 순서로 R2 모듈의 클래스는 모두(`ScriptClassOrder` 순), 다른 모듈은 바뀐 기반의 Sparks 파생만 준비한다. 클래스 등록 본문의 준비 모드(`StageScriptClass` — 캡처·소유 component 대조·TypeRegistry 등록을 하지 않고, 기반이 준비에 있으면 그 schema를 쓴다)가 `ScriptRevisionStage`에 기록·TypeSchema·RuntimeTypeOps를 쌓는다.
  - 판정(b-D2)은 준비 직후 한다. 기록 비교(필드 schema·필드 위치·사슬 필드 수·hook·`@tick`·기반·`$init` 본문 hash·이벤트·소유 component)가 같고 기반이 준비에 없으면 준비를 버린다(R1). 파생이 버린 준비를 보지 않는다.
  - 지운 클래스는 새 bytecode에 없는 기록이다. 남는 파생이 있으면 거부한다.
  - VM `PlanReload` → 확정 자리 예약 → TypeRegistry(기반부터 `RegisterRevision`·새 클래스 `Register`, 새 revision의 `HasSameObjectLayout`이 다르면 EI6c로 거부) → VM `ApplyReload` → 확정.
  - 확정: 기록 교체(`classes_`·공유 번호 표·instance 상태·기반 포인터), 새 클래스는 그 모듈 범위 끝에 넣는다, 지운 클래스 해제, 공유 모듈 항목의 등록 서명 갱신, 캡처 재생성, 객체 revision 교체.
  - 끝에 `CollectRetired` 뒤 `ReleaseRetiredClasses`다.
- **범위 밖 거부(Unsupported, reason이 단계를 말한다):**
  - 수명 hook·`@tick` 변경 — EI6b2.
  - 노출 이벤트가 있는 클래스(옛·새 어느 쪽이든, 기반 사슬 포함)와 이벤트 있는 새 클래스 — EI6b3.
  - 선언 enum·struct 변경 — EI6b4(서명이 이제 멤버 이름·배치·타입 표기·ID·대상까지 본다 — 합류 열쇠도 같이 엄격해졌다).
  - 다른 runtime과 함께 쓰는 등록(제공 runtime 둘 이상 또는 이 runtime이 등록 runtime이 아님) — EI6b5.
  - 기반 변경·소유 component(옛·새)·엔진 배치 변경 — EI6c.
  - 바뀐 기반의 파생이 다시 빌드되지 않은 모듈에 있음.
- **되돌리기:** TypeRegistry 거부·배치 불일치·VM 적용 실패는 같은 순서로 옛 등록 입력을 다시 revision으로 등록하고(새 클래스는 해제) 준비를 버린다. 되돌리기 자체의 실패는 계약 위반이라 원인 로그 뒤 Fatal이다.
- **옛 기록(b-D6):** 바꾸거나 지운 기록은 `retiredClasses_{record, revision, unregister}`에 두고, `TypeRegistry::HasRevision(id, revision)`이 거짓이 되면 놓는다(reload 끝·프레임 끝). 옛 캡처는 교체 때 바로 놓는다.
- **지운 클래스:** 확정에서 `Unregister`한다. instance가 없는데(VM 계획) Busy면 계약 위반이라 Error 로그를 남기고 `unregister` 표시로 프레임 끝에 다시 해제한다.
- **교체 대기(b-D5 5):** `ReplaceRevision`이 실패한 객체는 `pendingReplacements_`에 두고 Warning을 남긴다. 프레임 끝(`NotifyFrameEnd`)마다 다시 한다. Busy·할당 실패는 남기고, 객체가 없어졌거나 이미 새 revision이면 뺀다. 그 밖의 실패는 Warning 뒤 뺀다.
- **보고(b-D7):** `ScriptReloadReport`에 `typeRevisions`·`addedClasses`·`removedClasses`·`replacedObjects`·`pendingReplacements`를 더했다(적용 로그 한 줄에도). 진단 `RetiredClassRecords()`·`PendingReplacements()`.
- **결정 변경:**
  - b-D5 6의 `ProbeDefaults`는 reload에서 하지 않는다. 탐침 객체는 수집 전까지 instance로 남아 교체 대기와 클래스 삭제 거부(VM 계획 R3)를 낳고, 전체 수집은 프레임을 막는다. 새 객체의 기본값은 시험이 본다.
  - 되돌리기는 lease의 schema·ops가 아니라 처음 넘긴 등록 입력(`ScriptClassRecord::registeredSchema`·`registeredOps`)을 다시 넘긴다. 등록 사본은 객체 밖 필드 칸을 dispatcher로 채워(XF-D4) 다시 넘기면 InvalidArgument다.
  - 엔진 경로 쓰기(편집·override·저장 복원 — 객체 밖 필드 `Commit`)도 VM 쓰기 bit를 켠다(`VmSession::MarkHostWrite`). 켜지 않으면 reload가 그 값을 쓰지 않은 필드로 보고 새 기본값으로 덮는다(SparksReload K5 개정 11).
  - 필드 dispatch(b-D3)의 지운 필드는 원인 Error 로그 뒤 WrongContext다(경로 읽기가 실패한다).
- **시험:**
  - ScriptRuntime `ScriptReload_*` 10개:
    - `FieldChangesRevision`: 필드 추가 → revision 2, 객체 둘 교체, retired 0, 새 필드 경로 읽기·쓰기. 필드 삭제 → 경로가 닿지 않음. 기본값 변경 → 쓴 필드 유지, 쓰지 않은 객체·새 객체는 5.
    - `DerivedChainRevision`: 기반 필드 추가로 파생도 revision(2), 엔진 경로로 쓴 파생 필드 유지, 새 기반 필드는 새 기본값.
    - `AddAndRemoveClasses`: 추가(Counter는 R1로 revision 1 그대로), instance 없는 삭제(NotFound), instance 있는 삭제는 VM 계획 거부.
    - `BorrowedObjectWaits`: Borrow 중 교체 대기, 그동안 옛 revision 함수표가 FieldId로 밀린 필드를 찾음, 프레임 끝 교체, 지운 필드는 원인 로그.
    - `RefusesOtherChanges`: hook(EI6b2)·이벤트(EI6b3)·struct(EI6b4) 거부와 등록 타입 수 그대로.
    - `SharedRuntimesJoin`: 공유 등록의 R2는 EI6b5.
    - `RevisionAllocationFailures`: 할당 실패 전수(OutOfMemory면 옛 schema — 새 객체에도 Extra 없음, 옛 기록 없음).
  - ScriptWorld `ScriptWorld_ReloadRevisionInWorld`: World Actor의 기본값 변경 R2가 프레임 끝에 적용되고 외부 Tick 등록은 그대로다. 거부 시험은 hook 변경(EI6b2)으로 바꿨다.
  - Core `TypeRevision_RegistersAndRetires`에 `HasRevision`(현재·retired·회수 뒤·해제 뒤·없는 ID).
- 결과: ScriptReload 10, ScriptWorld_Reload 5, TypeRevision 6, Script 327, Sparks 417 통과.
- 다음: EI6b2(수명 hook·`@tick` 변경 — 32.9절).

### 32.9 EI6b2 상세 — 수명 hook·`@tick` 변경(개정 243)

2026-12-14 코드 확인:

- World는 외부 통로 hook 비트를 객체에 캐시한다: Actor는 `ActorRecord::externalHooks`(Awake 직전), Component는 `externalHooks_`(OnAwake 앞). Tick 등록·실효 설정(`EffectiveTickSettings`)·Start 보류·Tick 의존 판정이 이 캐시를 본다. hook 호출 자체(`ExternalLifecycleOf`)는 객체의 지금 타입 함수표를 본다.
- 클래스 `@tick` 기본값(`ExternalTickDefaults`)은 생성 경로가 객체의 저장 Tick 설정에 한 번 쓴다(`ApplyExternalTickDefaults` — decode 경로는 쓰지 않는다). 등록은 `RefreshTicks`가 캐시 비트와 저장 설정으로 다시 맞춘다(Playing일 때만 — 시작 전이면 시작 등록이 지금 값을 본다).
- VM R2는 hook 본문을 옮기고, 취소된 Start는 새 클래스에 Start가 있을 때만 다시 부른다(SparksReload K6). Start가 없어지면 그 실행은 취소만 되고 runtime Start 상태는 Running으로 남는다(실행 0).
- ScriptWorld service(`WorldService`)는 서비스 상태에 hook 비트·함수표 포인터·이름(클래스 기록 문자열)을 캐시한다. R2 교체 뒤 옛 revision이 회수되면 함수표·이름이 매달린다(EI6b1의 빈틈 — 서비스 클래스의 필드 변경도 해당).
- 엔진 C++ 클래스 중 생성자가 Tick phase·interval·priority 기본값을 바꾸는 것은 없다(시험 접근자뿐).

결정:

- **b2-D1 판정:** hook 비트·`@tick` 차이는 더는 거부하지 않는다(R2 클래스의 한 갈래다). 이벤트·기반·소유 component 등 다른 범위 밖 거부는 그대로다.
- **b2-D2 revision 관찰자:** `ScriptRuntime::SetRevisionObserver(fn(user, ObjectHandle, const ExternalTickDefaults& previous), user)`를 더한다. 객체의 TypeSchema revision을 바꾼 직후(reload의 즉시 교체와 프레임 끝 교체 대기 처리 모두) 객체마다 한 번 부른다. `previous`는 교체 **직전 객체 revision**의 `@tick` 기본값이다(`ObjectRegistry::AcquireType`으로 읽는다 — 교체 대기 중 reload가 또 와도 객체가 실제로 가졌던 값이다). hook·`@tick`이 같아도 부른다(서비스 함수표 갱신 — b2-D5). 교체를 직접 하는 도우미 `ReplaceObjectRevision`이 조회·교체·알림을 묶는다. 조회 실패는 교체 실패와 같게 다룬다(Busy·할당 실패는 대기, 없어진 객체는 뺀다). 콜백은 VM을 부르거나 instance를 붙이고 떼지 않는다(Tick 상태 관찰자와 같다).
- **b2-D3 World 적용:** `World::ApplyExternalRevision(ObjectHandle object, const ExternalTickDefaults& previous)`를 더한다(Actor·Component).
  - 캐시 hook 비트를 객체의 지금 타입에서 다시 읽는다(시작 전 객체면 Awake가 어차피 다시 읽는다).
  - `@tick` 값은 필드(phase·interval·priority)마다 UE CDO 전파와 같은 규칙이다: 옛 실효값(옛 지정, 없으면 `TickSettings{}` 기본값)과 객체의 저장 값이 같으면(사용자가 바꾸지 않았다) 새 실효값(새 지정, 없으면 기본값)으로 바꾼다. 다르면 둔다. 바꾼 결과가 유효하지 않으면 원인 Warning 뒤 저장 값을 그대로 둔다. 쓰기는 생성 setter(`AssignTickSettings` — 변경 통지)이고 편집 효과(Tick 다시 등록 표지)는 잡아 둔다.
  - 끝에 `RefreshTicks`로 등록을 맞춘다(Tick 추가면 등록, 삭제면 해제, 값 변경이면 제자리 갱신). 멈춘 Tick(`StopExternalTicks`)은 그대로 멈춘 채다.
  - 파괴 대기면 할 일이 없다(성공). 다른 World·없는 객체는 StaleHandle·Destroyed다.
- **b2-D4 Start:** reload 끝(Tick 상태 알림 뒤)에 `SettleStarts()`를 부른다: Start가 없어져 실행이 취소된 객체는 Start 완료로 알린다(World의 Start 보류가 풀린다). 이미 시작한 객체에 새로 생긴 Start는 부르지 않는다(UE에서도 BeginPlay는 다시 돌지 않는다). 아직 Start 전인 객체는 World 시작이 지금 캐시 비트로 판단한다.
- **b2-D5 서비스:** ScriptWorld subsystem은 관찰자로 받은 객체가 서비스면 서비스 상태의 hook 비트·함수표·이름을 객체의 지금 타입에서 다시 읽는다(이름은 그 revision schema의 이름). 새 revision이 서비스가 받지 않는 것(LateTick·`@tick`)을 선언하면 Error 로그를 남기고 그것은 무시한다(서비스 생성 거부와 같은 이유 — 이미 적용된 reload라 되돌리지 않는다). 서비스가 아니면 `ScriptSession::OnRevision`이 `World::ApplyExternalRevision`을 부른다(StaleHandle·Destroyed 밖의 실패는 Warning).
- **시험(EI6b2):**
  - World `World_ExternalRevision*`: Tick 추가 → 등록, Tick 삭제 → 해제, `@tick` interval 변경이 저장 값을 따라감(사용자가 바꾼 값은 유지), 유효하지 않은 결과는 Warning 뒤 유지, 파괴 대기·StaleHandle.
  - ScriptRuntime `ScriptReload_HookRevision`: hook 추가·삭제·`@tick` 변경 reload가 적용되고 관찰자가 객체마다 옛 기본값과 함께 불린다, 교체 대기 객체는 프레임 끝 교체 때 불린다.
  - ScriptRuntime `ScriptReload_StartRemovedWhilePending`: 정지한 Start의 hook을 지우면 reload 끝에 Start 완료 관찰자가 불린다.
  - ScriptWorld `ScriptWorld_ReloadHookRevision`: World Actor에 Tick 추가 reload 뒤 프레임마다 Tick이 돈다, Tick 삭제 뒤 돌지 않는다, `@tick` interval 변경이 등록에 반영된다.
  - 거부 시험(`RefusesOtherChanges`·`ScriptWorld_ReloadRefusalKeepsRevision`)은 이벤트 변경(EI6b3)으로 바꾼다.

### 32.10 EI6b2 구현 — 수명 hook·`@tick` 변경(개정 244)

2026-12-14 구현. 32.9절 결정대로이고, 구현하며 바꾼 것은 "결정 변경"에 적는다.

- **판정(b2-D1):** `ReloadClasses`의 hook·`@tick` 거부를 뺐다. 차이는 R2 클래스 판정(`R2SameClass`)에만 쓴다.
- **revision 관찰자(b2-D2):** `ScriptRuntime::SetRevisionObserver`와 도우미 `ReplaceObjectRevision`(교체 직전 `AcquireType`으로 옛 `@tick` 기본값을 읽고 `ReplaceRevision` 뒤 관찰자를 부른다). reload의 즉시 교체와 `RetryReplacements`가 이 도우미를 쓴다. 이미 교체 대기인 객체는 다음 reload가 항목을 더하지 않는다(대기 항목은 객체마다 하나).
- **World(b2-D3):** `World::ApplyExternalRevision(object, previous)`와 Borrow 안 도우미 `ReviseExternalTicks`(`WorldExternalLifecycle.cpp`). 깬 객체(`ActorRecord::awake`·`Component::awake_`)만 캐시 hook 비트를 바꾸고, Tick 기본값은 필드마다 옛 실효값과 같을 때 새 실효값으로 생성 setter(`AssignTickSettings` — 편집 효과 잡음)로 쓴 뒤 `RefreshTicks`다. 클래스 phase 변환은 `ExternalTickPhaseOf` 하나로 모았다(`ApplyExternalTickDefaults`도 쓴다).
- **Start(b2-D4):** `ReloadModules` 끝 `NotifyTickStates` 뒤 `SettleStarts()`.
- **ScriptWorld(b2-D5):** `ScriptSession::OnRevision`(World 적용 — StaleHandle·Destroyed 밖은 Warning)을 `SetWorldCallbacks`가 붙이고 뗀다. `ScriptWorldSubsystem::OnRevision`은 서비스면 함수표·hook 비트·이름(새 revision schema 이름)을 다시 읽고, 읽지 못하면 Error 뒤 hook 비트·함수표를 비워 더 부르지 않는다. LateTick·`@tick`은 Error 뒤 무시(LateTick 비트를 지운다). 서비스가 아니면 `ScriptSession::OnRevision`으로 넘긴다. Bind·Unwind가 붙이고 뗀다.
- **결정 변경:**
  - b2-D3의 "결과가 유효하지 않으면 Warning"은 방어 갈래다: TypeRegistry가 유효하지 않은 Tick 기본값(음수 interval 등)을 등록에서 거부하므로 새 revision의 실효값은 늘 유효하다. 갈래는 남기고(원인 Warning) 시험하지 않는다.
  - 깨기 전 객체의 캐시 hook 비트는 바꾸지 않는다(Awake 경로가 지금 타입에서 읽는다 — Component의 Awake 통로 판정이 캐시를 본다).
- **시험:**
  - World `ExternalLifecycle_RevisionHooksAndDefaults`: fixture가 kind별 revision을 등록(`Derive(..., revise)`)하고 객체를 교체(`Replace`). Tick 삭제 → 등록 빠짐·통로 Tick 없음, Tick·기본값 추가 → PostPhysics·0.5·7과 재등록, 실행 중 바꾼 priority 유지·지정 빠진 phase·interval은 기본값, Component Tick 삭제, 회수·World 밖 handle 거부.
  - ScriptRuntime `ScriptReload_HookRevision`(Interval 추가·Tick 삭제·대기 중 reload 두 번의 옛 기본값·새로 생긴 Start는 돌지 않음), `ScriptReload_StartRemovedWhilePending`(정지한 Start hook 삭제 → 취소 1·재시작 0·reload 끝 Start 완료 관찰자 1회). `RefusesOtherChanges`는 이벤트·struct 거부만 본다.
  - ScriptWorld `ScriptWorld_ReloadHookRevision`(Tick 삭제·되살림의 등록 수와 프레임, `@tick` Interval 따라가기·실행 중 바꾼 값 유지·새 Actor, 옛 revision 회수), `ScriptWorldServices_ReloadRefreshesHooks`(service Beta에 FixedTick을 더한 revision이 돈다, LateTick revision은 Error 뒤 무시되고 Tick이 멈춘다, 옛 revision 회수). 거부 시험은 이벤트(EI6b3)로 바꿨다.
- 결과: ExternalLifecycle 26, ScriptReload 12, ScriptWorld_Reload 6, ScriptWorldServices 9, Script 331, Sparks 417, Tick 124 통과.
- 다음: EI6b3(노출 이벤트 변경 — 32.11절).

### 32.11 EI6b3 상세 — 노출 이벤트 변경(개정 245)

2026-12-14 코드 확인:

- 노출 이벤트(`ScriptEventRecord`)는 클래스 기록이 쥐고, 이벤트 함수표의 context가 그 기록이다. 함수표는 공유 번호로 지금 클래스 기록을 찾은 뒤 **번호(`events[index]`)로** 이벤트를 고른다(필드 b-D3 전과 같은 빈틈).
- instance 이벤트 상태(`ScriptEventBlock`)는 사슬 노출 이벤트 수만큼의 `FrameEvent`이고 `chainIndex`로 고른다. `FrameEvent`는 이동 금지이며 배치(`FrameLayout`)를 포인터로 쥔다(이벤트 기록의 것 — 옛 기록이 회수되면 매달린다). 상태(`FrameEvent::State` — native 구독·리플렉션 바인딩·미해결 레코드)는 힙에 있고 delegate 항목은 상태 주소를 쥔다.
- R2 클래스 판정(`R2SameClass`)은 이벤트 수와 등록 필드만 본다. 등록 필드 비교(`R2SameField`)는 이벤트 매개변수의 **수**만 봐서, 매개변수 형식만 바뀐 이벤트를 R1로 잘못 판정한다.
- VM 쪽 `on 발행자.이벤트` 연결과 `EMIT` key(`클래스.이벤트` — runtime 저장소 글자)는 VM R2(LC7b)가 다시 잇는다.

결정:

- **b3-D1 판정:** 노출 이벤트(옛·새·사슬·새 클래스)의 거부를 뺀다. `R2SameClass`는 사슬 이벤트마다 FieldId·이름·배치(크기·정렬·칸 수·digest)·매개변수 이름을 견준다.
- **b3-D2 이벤트 dispatch를 FieldId로:** 함수표가 지금 기록의 `events[index]`의 FieldId가 자기 FieldId와 다르면 FieldId로 찾는다. 없으면(지운 이벤트) 원인 Error 로그 뒤 WrongContext다(교체 대기 객체가 옛 함수표로 지운 이벤트를 부르는 경우).
- **b3-D3 Core `FrameEvent::TakeState(FrameEvent& source)`:** source의 상태(native 구독·리플렉션 바인딩·미해결 레코드)를 이 이벤트로 옮긴다. 이 이벤트는 상태가 없어야 하고 배치가 같아야 한다(크기·정렬·칸 수·오류 칸 offset·digest — 바인딩이 배치 digest로 frame을 대조한다). 옮긴 상태는 이 이벤트의 배치를 쓴다. source에 상태가 없으면 할 일이 없다. 실패: 배치가 다르거나 이 이벤트에 상태가 있음 InvalidArgument, source가 발행 중 Busy.
- **b3-D4 instance 이벤트 블록 이전:**
  - 예약(아무것도 바꾸기 전)에서 R2 클래스 instance 중 블록이 있는 것마다 새 기록의 블록을 만든다. 할당 실패는 OutOfMemory 거부, 발행 중인 블록이 있으면 WrongContext 거부다(reload는 발행 밖이어야 한다). 되돌리기는 만든 블록을 놓는다.
  - 확정의 기록 교체에서 새 사슬 이벤트마다 같은 FieldId의 옛 사슬 이벤트를 찾아 `TakeState`로 옮긴다. 배치가 달라 옮길 수 없으면 그 바인딩을 버리고 Warning(클래스·이벤트·버린 바인딩 수)이다. 옛 사슬에만 있는(지운) 이벤트에 바인딩이 있었으면 Warning 뒤 버린다. 옛 블록은 놓는다.
- **b3-D5 VM:** `on` 연결·`EMIT`은 VM R2와 기록의 key가 맞춘다(엔진 쪽 할 일 없음). 엔진 쪽 발행(`broadcastFromFrame`)은 지금 기록의 이벤트로 Sparks handler에 넘긴다.
- **시험(EI6b3):**
  - Core `FrameEvent_TakeState`: 구독·바인딩·미해결 레코드가 옮겨져 발행이 닿는다, 원본은 빈다, 배치 다름·상태 있음 InvalidArgument, 발행 중 Busy, 빈 원본은 성공.
  - ScriptRuntime `ScriptReload_EventRevision`: 이벤트를 둔 클래스의 필드 추가 R2 뒤 C++ 구독·바인딩이 남아 `EMIT`이 닿는다, 이벤트 추가(새 이벤트 구독 가능), 매개변수 형식 변경은 바인딩을 버리고 Warning, 이벤트 삭제는 Warning, 교체 대기 객체의 옛 함수표 구독이 FieldId로 맞는 이벤트에 닿는다, 매개변수 형식만 바꾼 revision이 R2로 판정된다.
  - 거부 시험(`RefusesOtherChanges`·ScriptWorld 거부)은 struct 선언 변경(EI6b4)으로 바꾼다.

### 32.12 EI6b3 구현 — 노출 이벤트 변경(개정 246)

2026-12-14 구현. 32.11절 결정대로이고, 구현하며 바꾼 것은 "결정 변경"에 적는다.

- **판정(b3-D1):** `ReloadClasses`의 이벤트 거부 둘을 뺐다. `R2SameEvents`(`ScriptReloadClasses.cpp`)가 사슬 이벤트마다 FieldId·이름·배치(크기·정렬·칸 수·오류 칸 offset·digest)·매개변수 이름을 견주고 `R2SameClass`가 쓴다.
- **dispatch(b3-D2):** `ScriptEventOps::EventFor`가 번호 칸의 FieldId가 다르면 FieldId로 찾는다. 없으면 Error("no longer declared") 뒤 null → 부른 쪽 WrongContext.
- **Core(b3-D3):** `FrameEvent::TakeState`(`FrameEvent.cpp` — 배치 비교 `SameFrameEventLayout`).
- **블록 이전(b3-D4):** 예약 검사 뒤, 서명 단계 전에 R2 클래스 instance마다 새 블록을 만든다(`MakeScriptEventBlock` — 발행 중이면 `ScriptEventBlockBusy`로 WrongContext 거부, 원인 "reload outside the event broadcast"). 거부·되돌리기는 `FreeScriptEventBlock`. 확정의 기록 교체에서 `MoveScriptEventBlock`(`ScriptEventOps::MoveBlock`)이 같은 FieldId 이벤트의 상태를 `TakeState`로 옮기고, 배치가 달라 옮기지 못한 상태·지운 이벤트의 상태는 Warning(클래스·이벤트·버린 바인딩 수) 뒤 버린다. 쓰지 못한 새 블록이 남으면 Error 뒤 놓는다(계약 위반 갈래). instance 상태의 기록은 교체 대기 객체도 새 기록으로 바뀐다(블록도 함께 옮긴다).
- **결정 변경:**
  - Core `TypeLease::HasSameObjectLayout`(객체 안 필드 비교 `SameInObjectFields`)이 host 이벤트 필드(이벤트 연산표의 context가 있다 — 상태가 host 쪽, 객체 밖)를 객체 안 필드로 세어 이벤트를 더하거나 지운 revision을 "엔진 객체 배치 변경(R3)"으로 거부했다. host 이벤트 필드를 객체 밖 필드로 센다(`IsHostEventAt`). 생성 이벤트(`Event<>` 멤버, context 없음)는 그대로 객체 안이다.
  - b3-D2에 배치 검사를 더했다: 찾은 이벤트의 배치가 함수표(옛 revision)의 배치와 다르면 Error("changed its parameters") 뒤 WrongContext다. 옛 함수표로 만든 frame을 매개변수가 바뀐 이벤트에 넘기지 않기 위해서다(교체 대기 객체).
  - 정적 멤버 이름 `Move`가 `rocks::Move`를 가려 `MoveBlock`으로 했다.
- **시험:**
  - Core `FrameEvent_TakeState`: 빈 원본 성공, 넓은 배치 InvalidArgument, 상태 있는 대상 InvalidArgument, 구독·미해결 레코드가 옮겨져 발행이 대상에서 닿음, 발행 중 TakeState는 Busy.
  - ScriptRuntime `ScriptReload_EventRevision`: Rang 앞에 Tolled를 더한 R2(타입 revision 1, b는 Borrow로 교체 대기) 뒤 a의 구독이 새 함수표 발행에 닿는다, 교체 대기 b의 옛 함수표 발행이 FieldId로 Rang을 찾아 닿는다, 새 이벤트 Tolled 구독·발행, 프레임 끝 교체 뒤에도 닿는다. 매개변수 형식만 바꾼 revision은 R2(타입 revision 1)이고 Rang 구독은 release·Warning, 교체 대기 b의 옛 함수표 발행은 WrongContext·Error, Tolled 구독은 남는다. 이벤트 삭제는 Warning 뒤 release, 옛 기록 회수 0. 엔진 쪽 발행(`broadcastFromFrame`)으로 본다 — VM `EMIT`의 C++ 구독 전달은 기존 `ScriptClassEvent` 시험이 같은 블록 경로로 본다.
  - `RefusesOtherChanges`는 struct 거부만 본다. ScriptWorld `ScriptWorld_ReloadRefusalKeepsRevision`은 struct를 더한 revision(EI6b4)으로 바꿨다.
- 결과: FrameEvent 14, Event_ 66, ScriptReload 13, ScriptClassEvent 10, ScriptWorld_Reload 6, ScriptWorldServices 9, ExternalLifecycle 26, ExternalField 35, Revision 51, Script 332, Sparks 417 통과.
- 다음: EI6b4(Sparks enum·struct 선언 변경 — 32.13절).

### 32.13 EI6b4 상세 — Sparks enum·struct 선언 변경(개정 247)

2026-12-14 코드 확인:

- Sparks enum·struct는 모듈 등록에서 TypeRegistry 값 타입으로 등록한다(`RegisterEnums` — native 키는 `ScriptEnumRecord` 주소, struct 등록 — `RegisterStruct`, native 키는 기록의 `ErasedStructLayout`, 함수표는 `MakeErasedStructOps`). 기록은 runtime의 `enums_`·`structs_`가 쥐고, struct 기록은 멤버 struct lease·값 연산(`inners`)·상자 멤버 기록·host 배치 번호(`host_.AddStructLayout` — 배치 표는 지우지 않고 `retired` 표시만 한다)·기본 이미지를 가진다.
- `TypeRegistry::RegisterRevision`은 클래스만 받는다(TR-D2 — 다른 종류는 Unsupported). 필드 대상(값·원소·key) 레코드 포인터와 의존 계수는 등록 때 정해진 revision을 가리킨다(TR-D7). `TypeStats::boundToRetired`는 base·subobject만 센다.
- 판정은 모듈 단위다: 등록 서명이 다르고 선언 타입 서명(`ReloadAppendDeclaredTypes`)도 다르면 EI6b4로 거부한다. 다른 모듈의 클래스가 바뀐 struct를 필드로 써도 그 모듈의 등록 서명은 타입 표기(이름)만 담아 같을 수 있다.
- VM(SparksReload K4 형식 v6)은 필드의 형태 표기(struct 배치·enum case를 펼친 글자)가 다르면 그 필드를 "손실"(새 기본값)로 둔다. struct 재귀 migration·enum case 대응은 EI 몫으로 남겨 두었다(SparksReload 5절 한계).

결정:

- **b4-D1 나눔:** 셋으로 나눈다.

  | 단계 | 내용 |
  |---|---|
  | EI6b4a | Core: TypeRegistry enum·struct revision(TR-D2 확장), `boundToRetired`가 필드 대상도 센다 |
  | EI6b4b | ScriptRuntime: 선언 enum·struct 교체, 그것을 쓰는 struct·클래스의 R2, 옛 기록 수명, 되돌리기 |
  | EI6b4c | VM 값 migration: struct 멤버 재귀 대응, enum case 이름 대응(SL 12.4 보존 규칙 — 그전에는 VM의 지금 규칙대로 새 기본값과 손실 보고) |
- **b4-D2 Core API(EI6b4a):** `RegisterRevision`에 두 overload를 더한다 — `RegisterRevision(current, const TypeSchema&, RuntimeStructOps)`, `RegisterRevision(current, const EnumSchema&, RuntimeEnumOps)`.
  - 검사는 `RegisterStruct`·`RegisterEnum`과 같다(같은 본문을 교체 모드로 쓴다). `current`는 그 ID의 현재 token이어야 하고(아니면 StaleHandle) 현재 레코드의 종류가 overload의 종류와 같아야 한다(아니면 Unsupported — 클래스 overload와 같은 규칙).
  - ID·도구 이름·native 키 충돌은 옛 revision 자신을 빼고 본다. 성공하면 같은 잠금 안에서 옛 레코드를 세 색인에서 떼고 새 레코드를 넣는다(native 키가 바뀌어도 둘이 공존하거나 비는 순간이 없다). 옛 레코드는 retired, 옛 token은 무효다.
  - 옛 revision을 필드 대상·base로 가리키는 현재 레코드(클래스·struct)는 그대로 옛 레코드를 붙잡는다(TR-D7). host가 같은 묶음에서 그들도 revision으로 다시 등록한다. `TypeStats::boundToRetired`가 필드 대상(값·원소·key)이 retired인 현재 레코드도 센다(묶음 뒤 0 단언).
  - 문서: TypeRevision TR-D2·TR-D7 개정.
- **b4-D3 판정(EI6b4b):** 묶음 모듈의 선언 enum·struct마다 옛·새 선언 서명(한 타입 몫 — ID·종류·기본값 본문·멤버 이름·배치·타입 표기·ID)을 견준다.
  - 다르면 "바뀐 값 타입"이다. 바뀐 값 타입을 멤버(값·원소·key·Optional 안)로 쓰는 Sparks struct도 바뀐 값 타입이다(새 기록이 새 멤버 lease를 쥐어야 한다 — 고정점).
  - 바뀐 값 타입을 필드(값·원소·key·Optional 안)나 노출 이벤트 매개변수로 쓰는 클래스는 R2다. 그 모듈의 등록 서명이 같아도 그 클래스를 준비한다(파생 규칙과 같은 확장 — 32.8절 준비).
  - 새 선언은 등록, 없어진 선언은 쓰는 곳(다른 기록의 의존)이 없을 때 해제다. 쓰는 곳이 남으면(다시 빌드되지 않은 모듈) 원인과 함께 거부한다.
  - 공유 등록(다른 runtime이 합류한 모듈)의 선언 변경은 EI6b5까지 거부다(지금 b5 거부 경로).
- **b4-D4 준비와 적용 순서:**
  - 준비: 바뀐 값 타입마다 새 기록(enum — 값 표, struct — 멤버 schema·배치·함수표·상자 기록)을 만든다. struct 기본 이미지는 새 revision의 기본값 함수를 새 링크 모듈로 불러 준비에서 만든다(등록 때와 같은 경로 — 실패는 거부). host 배치는 새로 더한다(되돌리면 `retired` 표시).
  - TypeRegistry: enum → struct(멤버 먼저 — 의존 순) → 클래스 순으로 `RegisterRevision`·`Register`. 실패하면 역순으로 옛 입력을 다시 revision으로 등록해 되돌린다(b-D5와 같다).
  - 확정: `enums_`·`structs_`의 기록을 새 기록으로 바꾸고, 옛 기록은 retired 목록에 둔다(아래). 클래스 기록의 필드 기록(상자 형식의 struct lease·host 배치 번호)은 새 클래스 기록이 새 값 타입으로 만든 것이다.
- **b4-D5 옛 기록 수명:** 옛 enum·struct 기록은 그 TypeRegistry revision이 회수될 때까지 둔다(`HasRevision` — b-D6과 같은 retired 목록에 종류를 더한다). 옛 struct 기록의 host 배치는 기록을 놓을 때 `retired` 표시한다(옛 함수표의 교체 대기 객체가 그동안 쓴다).
- **b4-D6 VM 값(EI6b4c 전):** 형태가 바뀐 필드는 VM의 지금 규칙대로 새 기본값과 "손실"로 보고한다(`ScriptReloadReport`·적용 로그). EI6b4c가 이것을 보존 규칙으로 바꾼다 — 그 상세는 EI6b4c 착수 때 이 장에 적는다.
- **시험:**
  - EI6b4a Core `TypeRevision_ValueTypes`: struct·enum revision 등록(새 레코드가 현재, 옛 lease 계속 사용, 옛 token StaleHandle), native 키 교체(새 native 조회가 새 레코드, 옛 native 키는 없음), 도구 이름 유지, 종류가 다른 overload Unsupported, 현재가 아닌 token StaleHandle, 검사 실패(InvalidArgument), 옛 struct를 필드 대상으로 쓰는 클래스가 `boundToRetired`에 잡히고 그 클래스의 revision 뒤 0, 옛 레코드 회수(lease·의존 0 뒤).
  - EI6b4b ScriptRuntime `ScriptReload_StructRevision`: struct 멤버 추가 → struct·그것을 쓰는 클래스 R2(타입 revision 수), 새 객체의 기본값이 새 struct 기본 이미지, 다른 모듈 클래스가 그 struct를 쓰면 그 클래스도 R2, struct를 멤버로 쓰는 struct도 revision, `boundToRetired` 0, 옛 기록 회수. enum case 추가도 같다. 없어진 struct를 쓰는 곳이 남으면 거부. 할당 실패 전수(R2 할당 실패 시험에 struct 사례).
  - `RefusesOtherChanges`·ScriptWorld 거부 시험은 다른 runtime과 함께 쓰는 등록(EI6b5) 또는 소유 component 변경(EI6c)으로 바꾼다.

### 32.14 EI6b4a 구현 — Core enum·struct revision(개정 248)

2026-12-14 구현. 32.13절 b4-D2 그대로다.

- **API:** `TypeRegistry::RegisterRevision`의 struct·enum overload. 본문은 `RegisterStructRecord`·`RegisterEnumRecord`(교체 모드 — `RegisterStruct`·`RegisterEnum`은 replacing 없이 부른다). 교체 대상 확인은 `FindReplacedLocked`(token·종류 — 클래스 본문도 쓴다), 색인 교체는 `RetireLocked`(ID·도구 이름·native 키를 떼고 retired·revision 번호 — 세 본문 공용). 충돌 검사는 옛 revision 자신을 뺀다(native 키·도구 이름).
- **Stats:** `boundToRetired`가 필드 대상(값·원소·key)이 retired인 현재 레코드도 센다.
- **시험:** `TypeRevision_ValueTypes`(생성 fixture DefaultsMode·DefaultsPoint·DefaultsNest·DefaultsPair) — struct revision의 현재·옛 lease, 옛 token StaleHandle(revision·Unregister), Nest가 `boundToRetired` 1 → Nest revision 뒤 0, 옛 lease 반환 뒤 회수, 종류 다른 overload Unsupported, 검사 실패·다른 ID InvalidArgument, native 키를 바꾼 struct revision(옛 키 NotFound·새 키 revision 2), native 키를 바꾼 enum revision 뒤 옛 키로 다른 enum 등록 성공. `TypeRevision_Rejections`의 클래스 overload Unsupported는 그대로다.
- 결과: TypeRevision 7, TypeRegistry 10, Enum 45, Struct 204, Reflection 106, Script 332 통과.
- 다음: EI6b4b(ScriptRuntime 선언 enum·struct 교체 — 32.15절).

### 32.15 EI6b4b 상세 — 선언 enum·struct 교체와 정확한 되돌리기(개정 249)

2026-12-14 코드 확인(32.13절에 더해):

- 클래스 준비(`StageScriptClass`)는 필드 분류에서 struct 대상의 **현재** TypeRegistry 레코드(lease·값 연산)와 host 배치 번호(`StructLayoutIndex` — 타입마다 은퇴하지 않은 배치 하나)를 쥔다. 그래서 값 타입의 새 revision은 클래스 준비 **전에** TypeRegistry와 host에 있어야 한다.
- 지금 되돌리기(32.8절)는 옛 등록 입력을 다시 revision으로 등록한다. 값 타입이 바뀐 뒤에는 이 방법이 성립하지 않는다: 옛 클래스 함수표의 필드 thunk는 옛 struct의 native 키(옛 기록의 배치 주소)를 쥐는데, 다시 등록한 struct는 새 native 키라 `ResolveValueTypes`가 TypeMismatch다. 같은 이유로 struct를 옛 입력으로 다시 등록해도 그 struct를 쓰는 클래스가 옛 revision에 묶인 채 남는다.
- `RegisterStructs`·`RegisterEnums`·`RegisterStruct`는 등록·host 배치·기본 이미지를 한 번에 하고 기록을 `structs_`·`enums_` 끝에 넣는다(모듈 범위 `structEnd`·`enumEnd`).
- (EI6b1 빈틈) 객체 밖 필드 dispatch(`FieldFor` — b-D3)는 FieldId만 맞춘다. 교체 대기 객체가 옛 함수표로 형식이 바뀐 필드(int → double, 바뀐 struct)를 부르면 새 필드 기록이 옛 형식 버퍼에 쓴다.

결정:

- **b4b-D1 Core `TypeRegistry::RevertRevision(TypeRegistrationToken current, const TypeLease& previous) -> Result<TypeRegistrationToken>`:** 가장 최근 revision 등록을 정확히 되돌린다. `current`는 그 ID의 현재 token, `previous`는 같은 ID의 retired revision lease(호출자가 쥐어 회수되지 않았다)다. 현재 레코드에 lease·의존이 없어야 한다(Busy — 되돌리는 쪽이 준비 기록의 lease와 파생 등록을 먼저 놓는다). 한 잠금 안에서 현재 레코드를 세 색인(ID·도구 이름·native 키)에서 떼고 `previous` 레코드를 다시 넣어 현재로 둔다(retired 표지를 내린다 — revision 번호는 그대로). 뗀 레코드는 잠금 밖에서 해제한다(의존 대상 계수 내림 — `Unregister`와 같은 경로). 돌려주는 값은 `previous` 레코드의 token(옛 generation — 옛 token이 다시 유효하다)이다. 오류: 소유 스레드 WrongThread, current가 현재 token이 아님 StaleHandle, `previous`가 같은 ID의 retired 레코드가 아님 InvalidArgument, lease·의존 Busy, 옛 도구 이름·native 키를 그사이 다른 레코드가 차지함 AlreadyExists, 색인 할당 실패 OutOfMemory. 클래스·struct·enum 모두 받는다.
- **b4b-D2 클래스 되돌리기:** `ReloadClasses`의 되돌리기를 `RevertRevision`으로 바꾼다(파생부터 — 역순, 준비 기록의 새 revision lease를 먼저 놓는다, 새 클래스는 지금처럼 `Unregister`). 되돌린 뒤 지금 기록의 token은 옛 token 그대로다. 되돌리기는 revision 번호를 쓰지 않는다(32.8절 "옛 입력 재등록"을 대신한다). 실패는 계약 위반이라 원인 Error 뒤 Fatal(지금과 같다).
- **b4b-D3 값 타입 준비(클래스 준비 전):**
  - 바뀐 값 타입 집합(b4-D3 — 선언 서명 비교와 고정점: struct 멤버 대상, 모든 runtime 기록의 `fields` 대상 ID로 본다)을 정한다. 새 선언·없어진 선언도 셈한다.
  - 등록 본문을 "revision 모드"로 부른다(runtime의 값 타입 준비 문맥): `RegisterEnums`·`RegisterStructs`는 집합 안 타입만 등록하고(집합 밖의 같은 모듈 struct는 등록된 것으로 본다), 지금 기록이 있으면 `RegisterRevision(옛 token, ...)`, 없으면 `Register*`다. 새 기록은 `structs_`·`enums_`가 아니라 준비 목록(지금 기록 번호 또는 새 선언의 모듈)에 넣는다.
  - host 배치: `ScriptHost::SupersedeStructLayout(type)`이 지금 배치를 "대체됨"으로 둔다(타입 조회·`AddStructLayout` 중복 검사에서 빠지고, 번호로는 계속 쓴다 — 옛 함수표). 되돌리기는 `RestoreStructLayout(번호)`(새 배치를 은퇴, 옛 배치를 다시 현재로).
  - 집합 안 값 타입을 쓰는 클래스(필드 값·원소·key·Optional 대상, 노출 이벤트 매개변수)는 등록 서명이 같은 모듈에 있어도 준비한다(R2).
- **b4b-D4 확정:** 준비 목록의 기록을 지금 기록 번호에 바꿔 넣고(모듈 범위 그대로), 새 선언은 그 모듈 범위 끝에 넣는다(뒤 모듈 범위를 민다 — 새 클래스와 같다). 없어진 선언은 `Unregister`, 옛 revision에 묶인 의존이 남아 Busy면 retired 목록의 해제 대기로 두고 프레임 끝에 다시 한다(지운 클래스와 같다).
- **b4b-D5 옛 기록 수명:** 바꾼·지운 enum·struct 기록은 retired 목록(종류·ID·revision)에 두고 `HasRevision`이 거짓이 되면 놓는다. struct 기록을 놓을 때 그 기록의 host 배치를 은퇴시키고(`RetireStructLayoutAt(번호)`) 기본 이미지 상자를 놓는다(`ReleaseStructImagesAt(번호)`).
- **b4b-D6 되돌리기 순서:** 클래스 준비 버림 → 클래스 `RevertRevision`(역순) → 값 타입: struct(쓰는 쪽 먼저 — 등록 역순) → enum, 각각 `RevertRevision`(새 선언은 `Unregister`) → host 배치 복원 → 새 기록 해제. 실패는 Fatal.
- **b4b-D7 필드 dispatch 형식 검사(EI6b1 빈틈):** `FieldFor`가 찾은 필드 기록이 자기와 다르면 schema 형식(값·원소·key의 종류·대상 ID·flag)과 struct 대상 revision(필드 기록의 struct lease)이 같은지 본다. 다르면 원인 Error("changed its type ... older class revision") 뒤 null(부른 쪽 TypeMismatch)이다.
- **나눔:** EI6b4b1 = b4b-D1·D2(Core `RevertRevision`, 클래스 되돌리기 교체), EI6b4b2 = b4b-D3–D7.
- **시험:**
  - EI6b4b1 Core `TypeRevision_Revert`: 클래스·struct·enum revision을 되돌리면 옛 레코드가 현재(revision 번호·schema·native 조회·도구 이름), 옛 token이 다시 유효(`Unregister` 성공), 새 token StaleHandle, 새 레코드에 lease·의존이 있으면 Busy, previous가 다른 ID·현재 레코드면 InvalidArgument, 되돌린 뒤 retired 0. ScriptRuntime: 기존 되돌리기 시험(등록 실패·VM 실패·할당 실패 전수)이 그대로 통과하고, 되돌린 뒤 지금 revision 번호가 옛 번호다.
  - EI6b4b2 ScriptRuntime `ScriptReload_StructRevision`·`ScriptReload_EnumRevision`(32.13절 시험), 바뀐 struct 뒤 클래스 등록이 거부되는 reload의 되돌리기(옛 struct·클래스가 현재, `boundToRetired` 0), 교체 대기 객체의 옛 함수표로 형식이 바뀐 필드를 읽으면 TypeMismatch·Error.

### 32.16 EI6b4b1 구현 — Core `RevertRevision`, 클래스 되돌리기 교체(개정 250)

2026-12-15 구현. 32.15절 b4b-D1·D2 그대로다.

- **Core:** `TypeRegistry::RevertRevision`(`TypeRegistry.cpp`). 색인 공간을 잠금 밖에서 준비하고(`PrepareIndexes`), 한 잠금 안에서 현재 레코드를 목록·세 색인에서 떼고 되살릴 레코드를 색인에 넣는다. 색인 게시를 `IndexLocked`로 나눴다(`PublishLocked` = 색인 + generation + 목록 — 되살리는 레코드는 목록에 남아 있었고 generation이 그대로라 옛 token이 다시 맞는다). 뗀 레코드는 잠금 밖 `DestroyRecord`.
- **ScriptRuntime:** `ReloadClasses`의 `undoTypes`가 역순으로 `RevertRevision(staged.token, staged.previousLease)`를 부른다(새 클래스는 `Unregister`). 엔진 배치 검사 실패 갈래는 지역 새 revision lease를 놓고 되돌린다. 되돌리기 입력으로만 쓰던 클래스 기록의 `registeredSchema`·`registeredOps`를 지웠다.
- **시험:** Core `TypeRevision_Revert`(클래스 — 현재 레코드 previous InvalidArgument, 새 revision lease Busy, 다른 ID InvalidArgument, 되돌린 token의 generation이 옛 것, 두 번째 되돌리기 StaleHandle, revision 1·옛 도구 이름 조회·새 이름 NotFound·retired 0, 옛 token `Unregister` 성공 / native 키를 바꾼 struct와 enum의 되돌리기 — 옛 native 조회 revision 1, 새 키 NotFound / Nest가 새 Point에 묶이면 Point Busy, Nest부터 되돌리면 `boundToRetired`·retired 0). ScriptRuntime `ScriptReload_RevisionAllocationFailures`가 실패 뒤 지금 revision 1(옛 객체·새 객체)·retired 0, 성공 뒤 2를 본다.
- 결과: TypeRevision 8, ScriptReload 13, ScriptWorld 97, Script 332, TypeRegistry 10, Struct 204 통과.
- 다음: EI6b4b2(값 타입 준비·확정·옛 기록 수명·필드 dispatch 형식 검사).

### 32.17 EI6b4b2 구현 — 선언 enum·struct 교체(개정 251)

2026-12-15 구현. 32.15절 b4b-D3–D7이고 아래만 다르거나 더 정했다.

- **준비(`ScriptReloadValues.cpp` `StageValueTypes`):** R2 판정은 선언 enum·struct가 바뀐 모듈도 R2로 둔다(거부 삭제). 대상은 R2 모듈의 선언마다 선언 서명(`AppendDeclaredTypeSignature` — 서명 함수를 타입 하나 단위로 나눴다)이 다르거나 새 것, 그리고 바뀐·없어진 타입을 멤버 값·원소·키로 담는 struct(고정점)다. 대상 struct의 모듈이 다시 빌드되지 않았으면 Unsupported, 등록을 함께 쓰는 모듈이면 EI6b5 Unsupported다. 등록 본문(`RegisterEnums`·`RegisterStructs`·`RegisterStruct`)이 `valueRevision_` 동안 revision 모드로 돈다: 대상만 처리하고, 지금 기록이 있으면 그 lease를 먼저 쥔 뒤 `RegisterRevision`(없으면 등록), 준비 목록에 넣은 곧바로 옛 host 배치를 대체됨으로 둔다(`SupersedeStructLayout`). 대상이 아닌 선언 struct는 지금 기록이 있으면 등록됨, 없으면 건너뜀으로 시작한다. 지금 기록이 있는 struct가 새 bytecode에서 건너뛰어지면(멤버 형식 등) 그 사유로 Unsupported, enum case ID 발급 대기도 Unsupported다.
- **클래스:** 바뀐·없어진 값 타입을 필드 값·원소·키나 이벤트 매개변수로 쓰는 클래스는 필드 schema가 같아도 R2다(`UsesRevisedValueTypes`). R2가 아닌 모듈의 그런 클래스도 준비하고, 그 모듈이 다시 빌드되지 않았으면 Unsupported다.
- **확정(b4b-D4 정정):** 바뀐 기록도 제자리가 아니라 모듈 범위 끝으로 옮긴다 — 바뀐·새 기록을 등록 순(멤버 타입이 앞)으로 범위 끝에 넣어 모듈을 떠날 때의 역순 해제가 멤버 lease에 막히지 않는다. 바뀌지 않은 선언은 바뀐 타입을 담지 않으므로 앞에 남는다. 옛 기록은 확정 때 자기 lease와 기본 이미지를 놓는다(옛 revision이 회수될 수 있게 — 배치 은퇴는 기록을 놓을 때). 대체된 배치의 기본 이미지는 다시 만들지 않는다(`DefaultImage` StaleHandle — 지금 revision 값과 모양이 다르다).
- **옛 기록 수명(b4b-D5):** `ReleaseRetiredValues`는 회수·놓기를 놓은 것이 없을 때까지 되풀이한다(struct 기록을 놓으면 멤버 revision이 회수된다). reload 끝과 `NotifyFrameEnd`가 `ReleaseRetiredClasses` 뒤에 부른다.
- **되돌리기(b4b-D6 정정):** 클래스 되돌리기·준비 버림 뒤 값 타입을 등록 역순으로 struct마다 자기 lease를 놓고 host 배치를 복원(`RestoreStructLayout` — 새 배치 은퇴, 옛 배치를 다시 지금으로)한 다음 `RevertRevision`(새 선언은 `Unregister`)하고 기록을 곧바로 놓는다(그 멤버 lease가 다음 되돌리기를 막지 않게).
- **필드 dispatch(b4b-D7):** 값·원소·키의 종류·대상 ID와 struct lease revision을 본다(flag는 보지 않는다 — 노출 변경은 등록 비교가 맡는다).
- **시험:** `ScriptReload_StructRevision`(멤버 추가 → Pair revision 2·클래스 R2·새 멤버 기본값·옛 기록 0·`boundToRetired` 0, struct 삭제 → 등록 해제), `ScriptReload_StructRevisionPending`(Borrow 중 객체의 struct 필드 읽기 실패·Error, 프레임 끝 교체 뒤 옛 클래스·struct 기록 사슬 회수), `ScriptReload_EnumRevision`, `ScriptReload_StructRevisionRollback`(struct 변경 + 기반 변경 거부 → Pair revision 1·옛 배치 그대로, 다음 reload가 revision 2), `ScriptReload_StructAllocationFailures`(할당 실패 전수). 거부 시험(`ScriptReload_RefusesOtherChanges`·`ScriptWorld_ReloadRefusalKeepsRevision`)은 기반 클래스 변경(R3 — EI6c)으로 바꿨다.
- 결과: ScriptReload 18, ScriptWorld 97, TypeRevision 8, Script 337, Sparks 417, Struct 208, Enum 46, ExternalField 35 통과.
- 다음: EI6b4c(VM 값 migration — 상세를 먼저 적는다).

### 32.18 EI6b4c 상세 — VM 값 migration(개정 252)

2026-12-15 코드 확인:

- VM reload 계획(`VmSessionReload.cpp` `PlanReload`)은 새 클래스 필드마다 원천 옛 필드(이름, 없으면 `@formerly`)를 찾고 타입 표기·형태 표기·bank·slot이 모두 같으면 "옮김"(`fieldMap_`), 아니면 "손실"(새 기본값)이다. 새 저장소 준비가 옮김 필드만 옛 slot을 복사한다(쓰기 bit가 있을 때 — K5).
- Sparks enum 값은 Scalar 1(선언 순 case 번호), `E?`는 Scalar 2(있음 표지, case 번호), Sparks struct 값은 Buf 1의 struct 버퍼(Scalar·Ref·Buf 구역 — TYPE 배치), `S?`는 같은 Buf 1이고 없음은 null이다. 컨테이너는 Buf 1의 컨테이너 버퍼(원소 배치 — `valueBank`·`valueSlots`, Map·Set은 해시 색인)다.
- 클래스 필드·struct 멤버의 Sparks enum·struct 대상은 그 모듈의 TYPE 표에 늘 실린다(`FieldTargets` — 다른 모듈 선언도 `<경로>:` 이름으로). 그래서 옛·새 모듈의 TYPE 표가 옛·새 배치·case 목록·멤버 FieldId를 모두 준다(형태 표기를 파싱하지 않는다).
- SL 12.4 보존 규칙: 필드 값은 FieldId로 보존, enum은 case 이름으로 다시 대응(삭제된 case는 첫 case와 보고), struct·컨테이너 원소는 FieldId 단위 재귀 migration.

결정:

- **c-D1 나눔:** EI6b4c1 = 단일 값(필드 형식이 `E`·`E?`·`S`·`S?` — Sparks enum·struct, 멤버 재귀), EI6b4c2 = 컨테이너(`Array`·`Set`·`Map`의 원소·키·값과 그 안 Optional의 Sparks enum·struct — Set·Map은 바뀐 키로 색인을 다시 만든다). c1에서 컨테이너 멤버·필드는 지금처럼 손실이다.
- **c-D2 판정(계획):** 원천 옛 필드가 있고 bank·slot·타입 표기가 같지만 형태 표기가 다르며 필드 형식이 c1 범위면 "변환"(새 운명 `VmFieldConverted`)이다. 변환 필드는 `fieldMap_`에 넣지 않는다 — 옛 revision 코드의 필드 위치 번역이 닿지 않으므로 그 필드를 참조하는 함수는 "필드 깨짐"이고 그 실행은 손실 필드와 같이 취소된다(옛 코드는 옛 배치를 읽는다).
- **c-D3 값 규칙:** 쓰기 bit가 없으면 새 기본값("기본값" — K5 그대로), 있으면 변환하고 bit를 옮긴다.
  - enum: 옛 case 번호 → 옛 TYPE의 case 이름 → 새 TYPE의 같은 이름 번호. 없거나 옛 번호가 범위 밖이면 첫 case(0)와 손실이다. `E?`는 있음 표지를 그대로 두고 있을 때만 대응한다.
  - struct: 결과는 새 배치의 새 버퍼다. 바탕은 새 기본값(필드 기본값 레코드의 그 필드 값 — 없으면(null `S?`) 새 TYPE 기본값 함수 `$default`를 적용 준비에서 한 번 부른 값)이고, 새 멤버마다 옛 멤버를 FieldId(둘 다 있을 때 — `@formerly`는 manifest가 같은 ID로 푼다), 없으면 이름으로 찾는다. 타입 표기가 같고 c1 범위의 Sparks enum·struct(또는 그 Optional)면 재귀 변환, Sparks 형식을 담지 않은 같은 표기·bank·slot이면 slot 복사(Buf는 참조를 더한다), 그 밖(표기가 다름·컨테이너 안 Sparks 형식 — c2)은 바탕 값을 두고 손실이다. 원천이 없는 새 멤버는 바탕 값, 대응이 없는 옛 멤버는 버린다(손실 아님 — 삭제). 엔진 struct는 TYPE에 없고 reload로 바뀌지 않으므로 slot 복사다.
  - `S?`: 옛 값이 null이면 null, 아니면 위 struct 규칙이다.
- **c-D4 실패:** 변환 버퍼는 새 저장소 준비에서 만든다(새 저장소의 Buf처럼 자기 참조 — 되돌리기는 새 배열의 Buf를 놓는다). 할당 실패는 OutOfMemory, `$default` fault·없음은 기본값 레코드 재합성 실패와 같이 InvalidArgument이고 둘 다 아무것도 바꾸지 않는다.
- **c-D5 보고:** `VmReloadReport::converted`(손실 없이 변환한 필드)를 더한다. 일부라도 손실이면(삭제된 case·바뀐 멤버 표기·c2 몫) `lost`로 센다(값은 변환한 만큼 남는다). `.run`·ScriptRuntime 적용 로그에 converted를 더한다.
- **c-D6 엔진 쪽:** ScriptRuntime은 VM 저장소를 새 클래스 revision 함수표로 읽으므로 변경이 없다(로그·시험만).
- **시험:** VM conformance `ReloadFields`(Stats 멤버 추가 뒤 쓴 Level 유지, enum case 순서 변경 뒤 이름 대응), 새 `ReloadConvert` 사례(enum case 추가·삭제(첫 case·손실)·재배열, `E?` 있음·없음, struct 멤버 추가·삭제·재배열·표기 변경(손실)·`@formerly` 이름 변경, 중첩 struct, `S?` null·값, 쓰지 않은 필드는 기본값, 변환 필드를 참조하는 Keep 실행 취소, `$default`로 바탕을 만드는 `S?`), 할당 실패 전수. ScriptRuntime `ScriptReload_StructRevision`·`ScriptReload_EnumRevision`이 쓴 값 유지를 본다.

### 32.19 EI6b4c1 구현 — 단일 값 변환(개정 253)

2026-12-15 구현. 32.18절 c-D1–c-D6이고 아래만 더 정했다.

- **변환기(`SparksVm/Private/VmReloadConvert.h`·`.cpp` `VmReloadConverter`):** 옛 bytecode 모듈과 새 연결 모듈의 TYPE 표로 동작한다. `Classify(표기)`는 `Plain`(Sparks enum·struct를 담지 않은 표기 — 표기를 `<>,? `로 끊어 TYPE 이름과 대조), `Enum`·`OptionalEnum`·`Struct`·`OptionalStruct`, 그 밖(컨테이너 안 Sparks 형식 — c2)은 `Other`다. struct는 옛·새 배치가 같으면(멤버 수·이름·표기·bank·slot, 재귀 깊이 32에서 같다고 본다) 판정이 "옮김"이고 변환하지 않는다. 결과 버퍼는 `VmExecution::NewStruct`로 만든다(새 저장소의 Buf처럼 자기 참조). 손실은 `Lossy()`로 모은다(값은 변환한 만큼 남는다 — c-D5).
- **계획:** 계획 단계가 같은 변환기(시험용)로 형식을 가르고, 형태 표기만 다른 c1 필드를 `VmFieldConverted`(3)로 둔다.
- **적용:** 새 저장소 채우기에서 변환 필드는 쓰기 bit가 있으면 변환하고(바탕은 그 클래스 기본값 레코드의 필드 값 — null `S?`면 `$default`), bit를 옮긴 뒤 손실이 없으면 converted, 있으면 lost로 센다. 쓰기 bit가 없으면 defaulted다. 실패(할당·`$default`)는 새 저장소를 버리고 오류를 돌려준다(c-D4 — 아무것도 바뀌지 않는다).
- **보고:** `VmReloadReport::converted`, `.run` reload 줄 `lost N, converted N, removed N`, ScriptRuntime 적용 로그 `{Converted} fields converted, {Lost} fields lost`.
- **시험:** conformance 새 `Run/ReloadConvert`(enum case 추가·삭제·재배열, `E?` 있음·없음, struct 멤버 추가·삭제·재배열·표기 변경(손실)·`@formerly`, 중첩 struct, `S?` null·값, 쓰지 않은 필드 기본값, 변환 필드를 읽는 Keep 실행 취소 — `converted 5, lost 2, cancelled 1`), `ReloadFields` golden 갱신(converted 2), `SparksConformance_RunGoldenAllocationFailureReloadConvert`(할당 실패 전수 — 실패면 OutOfMemory·누수 0·다음 시도 기대값 같음). ScriptRuntime `ScriptReload_StructRevision`·`…Pending`·`…Rollback`·`…AllocationFailures`가 Tick이 쓴 `P.A`의 유지를, `ScriptReload_EnumRevision`이 case를 앞에 더해 번호가 바뀐 `Calm`의 이름 대응을 본다.
- 결과: SparksConformance 22, ScriptReload 18, Sparks 418, Script 337 통과.
- 다음: EI6b4c2(컨테이너 원소·키·값 변환 — Set·Map 색인 재구성).

### 32.20 EI6b4c2 상세 — 컨테이너 값 변환(개정 254)

2026-12-15 코드 확인:

- 컨테이너 버퍼(`VmContainers.cpp`)는 원소 배열(삽입 순서, 원소 하나 = key slot 뒤 값 slot — Set은 원소를 key 자리에)과 Map·Set의 열린 주소 해시 색인(원소 배열 뒤)이다. 원소 배치(`keyBank`·`keySlots`·`valueBank`·`valueSlots`)는 버퍼 머리에 있고 원소 형식 표기가 같으면 같다. Buf slot은 원소 버퍼의 참조 하나를 가진 포인터 비트다. `VmExecution::NewContainer(kind, marker, elements)`가 원소 묶음(Buf는 빌려 준다)으로 새 컨테이너와 색인을 만들고 같은 key는 InvalidArgument다.
- 타입 인자에는 `?`를 쓸 수 없고(SL 4장) Map key·Set 원소는 `==` 가능한 단일 값이다 — Sparks 형식 중 key가 될 수 있는 것은 enum(Scalar 1)뿐이다. 중첩 컨테이너(`Array<Array<Mode>>`·`Map<string, Array<Stats>>`)와 struct 멤버의 컨테이너는 쓸 수 있다.

결정:

- **c2-D1 범위·판정:** 변환 판정을 형식 표기 전체로 넓힌다 — 표기 안의 Sparks enum·struct 중 배치가 바뀐 것이 있고, 그것이 모두 옛·새 TYPE에 같은 종류로 있으면 "변환"이다(c1의 단일 값 종류 구분을 대체). 변환기는 표기를 재귀로 푼다: `T?`, `Array<T>`·`Set<T>`·`Map<K,V>`, Sparks enum·struct, 그 밖(배치가 같은 표기 — slot 복사, Buf는 참조를 더한다). struct 멤버의 컨테이너도 같은 규칙이다(c1에서 손실이던 몫).
- **c2-D2 원소:** 결과는 새 컨테이너 버퍼다 — 원소 배치는 옛 버퍼 그대로(표기가 같다), Array는 순서를 지킨다. struct 원소의 바탕은 새 TYPE `$default` 값이고 한 변환기에서 타입마다 한 번 불러 재사용한다(변환기가 끝날 때 놓는다). 원소가 없으면 옛 버퍼를 공유한다(참조 +1 — 원소 배치 정보만 있다). `C?`의 null은 null이다.
- **c2-D3 key 충돌:** Map key·Set 원소의 enum이 새 case 번호로 바뀌며 같은 key로 모이면(삭제된 case가 첫 case가 될 때) 삽입 순서로 먼저 온 원소를 남기고 뒤 원소는 버린다(손실). 충돌 검사는 새 case 수 크기의 표로 한다(원소 수에 비례). 색인은 `NewContainer`가 새로 만든다.
- **c2-D4 깊이·실패:** 재귀 깊이(멤버·원소 합) 상한 32를 넘으면 그 값은 바탕 값(struct는 새 기본값, 컨테이너는 빈 값이 아니라 옛 값을 버리고 바탕 값 — 필드면 새 기본값)이고 손실이다. 실패는 c-D4와 같다(할당 OutOfMemory, `$default` fault·없음 InvalidArgument — 아무것도 바꾸지 않는다). 새 컨테이너는 원소 수가 옛 것 이하라 단일 버퍼 상한을 넘지 않는다.
- **c2-D5 보고:** c-D5와 같다(일부라도 손실이면 lost).
- **시험:** conformance 새 `Run/ReloadContainers`(`Array<Mode>`·`Array<Stats>`·`Set<Mode>`(충돌)·`Map<Mode, int>`(충돌)·`Map<string, Stats>`·`Array<Array<Mode>>`·`Array<Mode>?` null·값·struct 멤버 `Array<Mode>`, 빈 컨테이너, 쓰지 않은 필드 기본값), `ReloadConvert` golden 갱신(필요하면), 할당 실패 전수 `SparksConformance_RunGoldenAllocationFailureReloadContainers`.

### 32.21 EI6b4c2 구현 — 컨테이너 값 변환(개정 255)

2026-12-15 구현. 32.20절 c2-D1–c2-D5이고 아래만 더 정했다.

- **변환기 API:** `VmReloadConverter`의 c1 종류 구분(`Classify`·`Enum`·`Struct`)을 `Convertible(표기)`(판정)와 `Value(표기, bank, slots, 옛, 바탕, 결과)`(slot 묶음 하나 — Buf는 포인터 비트, 결과는 참조를 쥔다)로 바꿨다. 필드·struct 멤버·컨테이너 원소가 같은 `ValueAt` 재귀를 쓴다: 배치가 같은 표기는 slot 복사, 종류가 바뀐 Sparks 이름이 있으면 바탕 값(손실), 그 밖은 컨테이너·struct·enum 규칙이다. 배치가 계약과 다르면(Buf 1이 아닌 컨테이너·struct, Scalar 1·2가 아닌 enum) InvalidArgument다.
- **컨테이너(`ContainerAt`):** 버퍼 종류가 표기와 다르면 InvalidArgument, 원소가 없으면 공유, 깊이 상한이면 같은 배치의 빈 컨테이너(손실)다. 원소를 임시 배열에 변환해 `NewContainer`로 만들고 만든 쪽 참조를 놓는다. enum key(Scalar 1)는 새 case 수 크기의 표로 충돌을 본다.
- **`$default` 기억:** 변환기가 타입마다 한 번 부른 값을 쥐고 소멸 때 놓는다(필드마다 변환기를 새로 만든다 — 기억은 한 필드 안 원소 몫).
- **적용:** 변환 필드 slot은 2 이하(`MaxConvertedSlots` — `E?`)이고 Scalar 또는 Buf여야 한다(아니면 InvalidArgument).
- **시험:** conformance 새 `Run/ReloadContainers`(삭제된 case가 든 `Array<Mode>`·`Array<Stats>`·`Array<Array<Mode>>` 손실, `Set<Mode>`·`Map<Mode, int>` key 충돌 — 먼저 온 원소, `Map<string, Stats>`·struct 멤버 `Array<Mode>` 변환, `Array<Mode>?` 값·null, 빈 컨테이너, 배치가 같은 `Array<string>` 옮김, 쓰지 않은 필드 기본값, 변환 필드를 쓰는 Keep 실행 취소 — `lost 5, converted 5, moved 1`), `SparksConformance_RunGoldenAllocationFailureReloadContainers`(할당 실패 전수).
- 결과: SparksConformance 23, ScriptReload 18, Sparks 419, Script 337 통과.
- 다음: EI6b5(32.2절 순서).

### 32.22 EI6b5 상세 — 공유 등록 R2(개정 256)

2026-12-15 코드 확인:

- 공유 객체(16장 20.3절 g2)의 모듈 항목은 제공 runtime 수와 등록 기록을 가진다. TypeRegistry 등록(token)은 처음 등록한 runtime의 기록(`registration`)이 쥐고, 그 runtime이 먼저 떠나면 기록을 공유 객체로 넘긴다(고아 기록 — 함수표 context, dispatch는 공유 번호로 runtime을 찾는다). 합류한 runtime의 기록은 등록을 쥐지 않는다.
- R2(`ReloadClasses`)는 runtime 하나 안에서 값 타입 준비(준비가 곧 `RegisterRevision`) → 클래스 준비·판정 → VM 계획 → 클래스 `RegisterRevision` → VM `ApplyReload` → 기록 교체 순이다. 등록을 함께 쓰는 모듈의 R2는 거부한다(EI6b5 몫). R1은 runtime마다 따로 한다(a-D3 — 등록이 같다).
- VM `ApplyReload`는 할당을 모두 마친 뒤 임시 반영 → 연결 다시 풀기(실패하면 되돌린다) → 확정(실패 없음 — 취소·큐 번역·Start 다시 부르기)이다. 같은 TypeSchema를 쓰는 runtime 여럿의 VM을 한꺼번에 바꾸려면 "모두 임시 반영에 성공한 뒤 확정"이 필요하다.

결정:

- **b5-D1 요청 단위:** `ScriptTypeShare::ReloadModules(program, executions, reason)`가 공유 객체의 모든 runtime을 한 요청으로 reload한다. program은 모듈 전체이고 runtime마다 자기 경로의 모듈을 고른다(runtime의 모든 경로가 program에 한 번씩 있어야 하고, program의 모듈은 어느 runtime이든 넣은 것이어야 한다 — 아니면 모듈 목록 변경 InvalidArgument, EI6b6). 어느 runtime이든 실행 중이면 WrongContext다. 보고는 runtime 합계다. `ScriptRuntime::ReloadModules`는 다른 runtime과 함께 쓰는 모듈의 R2를 지금처럼 거부한다(reason이 공유 요청을 가리킨다). R1은 혼자 해도 된다(지금 그대로).
- **b5-D2 VM 진행 문:** `VmSession::ApplyReload(plan, gate)`의 gate(`VmReloadGate` — 함수와 context)를 연결 다시 풀기 성공 뒤·확정 앞에서 부른다. gate가 오류를 돌려주면 연결 실패와 같은 되돌리기 뒤 그 오류다. gate 안에서는 session이 임시 반영 상태라 이 session의 실행·VM 호출을 하지 않는다. 대안(ApplyReload를 준비·확정·되돌리기 API 셋으로 나눔)은 지역 상태 수십 개를 계획 객체로 옮겨야 한다 — 중첩 gate가 같은 2단계 확정을 준다.
- **b5-D3 중첩 적용:** 요청의 runtime을 자리 순으로 늘어놓고 첫 runtime(바뀐 모듈이 있는 첫 runtime)이 이끈다(lead). runtime마다 `ReloadModules`의 본문을 돌되 VM 적용 gate가 다음 runtime의 본문을 부른다 — 가장 안쪽이 성공해야 바깥이 차례로 확정하고, 어디서든 실패하면 안쪽부터 되돌린다(각 runtime의 기존 거부 경로). lead만 TypeRegistry를 바꾼다(값 타입 `RegisterRevision`·등록·해제, 클래스 `RegisterRevision`·등록·해제와 되돌리기). 나머지(합류)는 lead가 만든 지금 revision을 쓴다: 값 타입은 `AcquireValueType`으로 새 revision을 확인하고 자기 기록·host 배치만 만들고, 클래스는 새 클래스의 공유 번호를 `FindClass`로 찾고 새 revision lease를 `Acquire`로 얻는다(배치 대조는 lead가 했다). 합류 runtime의 되돌리기는 TypeRegistry를 건드리지 않는다.
- **b5-D4 등록 보유 기록:** 등록을 쥔 기록(token)은 lead가 아닐 수 있다(다른 runtime의 기록이나 고아 기록). lead는 TypeRegistry 연산에 그 보유 기록의 token을 쓰고(되돌리면 돌아온 token을 그 기록에 쓴다), 확정에서 새 revision의 등록은 lead의 새 기록이 쥔다(`registration`). 바뀐 타입의 옛 보유 기록이 고아면 lead의 retired 목록으로 옮긴다(옛 revision 함수표 context — 회수되면 놓는다). 다른 runtime의 기록이면 그 runtime이 자기 교체에서 retired로 둔다(해제하지 않는다).
- **b5-D5 떠나기를 기록 단위로:** 한 모듈의 등록이 여러 runtime·고아에 나뉠 수 있으므로 `LeaveModule`은 모듈 표지(`registrant`) 대신 기록의 `registration`을 본다 — 마지막 제공이면 자기 등록 기록을 풀고 고아도 푼다, 아니면 자기 등록 기록만 공유 객체로 넘기고 나머지는 버린다. `registrant` 표지(모듈 항목·runtime 항목)는 없앤다.
- **b5-D6 나눔:** EI6b5a = VM gate(b5-D2), EI6b5b = 등록 보유 기록 찾기·기록 단위 떠나기(b5-D4·D5 — 동작 변경 없음), EI6b5c = 공유 요청·합류 모드·중첩 적용(b5-D1·D3·D4).
- **시험:** VM — gate 거부 뒤 session이 G5 대조로 그대로, gate 통과는 gate 없는 적용과 같음. ScriptRuntime — 같은 TypeRegistry 위 두 runtime(같은 모듈)의 필드 추가·enum·struct 변경 R2가 두 runtime 객체 모두에 적용(값 유지·새 기본값·revision 교체), 등록 runtime이 떠난 뒤(고아 등록) 남은 runtime 둘의 R2, 한 runtime의 VM 계획 거부(instance 있는 클래스 삭제)가 다른 runtime도 그대로 둠, 할당 실패 전수(어느 runtime에서 실패하든 둘 다 이전 revision·누수 없음), 혼자 하는 `ReloadModules`의 공유 R2 거부 reason, 떠나기 뒤 타입 해제(나뉜 등록).

### 32.23 EI6b5a 구현 — VM 진행 문(개정 257)

2026-12-15 구현. b5-D2대로다.

- **VM:** `VmReloadGate{proceed, context}`와 `VmSession::ApplyReload(plan, gate = {})`. G5 주입 뒤·확정 앞에서 gate를 부르고, None이 아니면 연결 실패와 같은 되돌리기 뒤 그 오류다.
- **시험:** conformance 실행기는 모든 적용을 진행 문으로 지나게 하고 적용에 성공하면 정확히 한 번 불렸는지 본다. G5 행렬(저장소 corpus)은 reload마다 되돌리기 주입과 진행 문 거부(InvalidArgument) 둘 다 돌려 session 상태 대조·주입 발생·누수를 본다.
- 결과: SparksConformance 23 통과.
- 다음: EI6b5b(등록 보유 기록·기록 단위 떠나기).

### 32.24 EI6b5b 구현 — 기록 단위 떠나기(개정 258)

2026-12-15 구현. b5-D5대로다(동작 변경 없음).

- **떠나기(`LeaveModule`):** 마지막 제공이면 자기 등록 기록을 풀고 공유 객체의 고아 기록도 푼다(고아가 없으면 할 일이 없다). 다른 runtime이 남으면 등록을 쥔 기록(`registration`)만 공유 객체로 넘긴다(그 수만큼 먼저 예약). `registrant` 표지(모듈 항목·runtime 항목)는 없앴다.
- **혼자 하는 R2의 공유 거부:** 제공 runtime이 둘 이상이거나 모듈에 고아 기록이 있으면(`ScriptSharedModule::HasOrphans`) 거부한다(등록 runtime이 아니라는 옛 조건과 같은 경우다 — 등록 runtime이 떠나면 기록이 고아가 된다).
- **등록 보유 기록 찾기(b5-D4)**는 쓰는 곳(EI6b5c)과 함께 넣는다.
- 결과: Script 337, ScriptWorld 97 통과.
- 다음: EI6b5c(공유 요청·합류 모드·중첩 적용).

### 32.25 EI6b5c 구현 — 공유 요청·합류·중첩 적용(개정 259)

2026-12-15 구현. b5-D1·D3·D4대로이고, 아래를 정했다.

- **lead는 모듈 단위:** 모듈마다 그 경로를 넣은 첫 runtime(자리 순)이 lead다(b5-D3의 "첫 runtime"을 모듈별로 좁혔다 — runtime마다 모듈 집합이 달라도 된다). runtime 본문(`ReloadModulesIn`)이 사슬 앞 runtime의 `modules_` 경로로 모듈마다 합류 표지(`joins`)를 만들고, 값 타입 준비(`ScriptValueRevision::Joins`)·클래스 준비(`ScriptRevisionStage::Joins`)가 그것을 본다.
- **사슬(`detail::ScriptReloadChain`):** 공유 요청이 runtime(자리 순)마다 고른 모듈(`modules`·`starts`)·보고 칸(`reports`)·lead가 바꾼 타입의 옛 revision(`revised` — 합류 runtime이 옛 기록을 그 번호로 retired에 둔다)을 쥔다. VM 진행 문 context는 `ScriptReloadStep`(사슬·자리)이고 `ScriptRuntime::ProceedReload`가 다음 runtime의 본문을 부른다. 바뀐 것이 없는 runtime도 다음을 부른다.
- **보유 기록(b5-D4):** `FindHolder`가 이 runtime → 공유 객체의 다른 runtime → 고아 순으로 `registration` 기록을 찾는다(없으면 InvalidArgument — 계약 위반). lead는 바뀐 클래스·값 타입의 `RegisterRevision`과 지운 타입의 `Unregister`에 그 token을 쓰고, 되돌리면 돌아온 token을 그 기록에 쓴다. 확정에서 `AdoptHolder`가 고아 기록을 lead의 retired 목록으로 옮기고(struct는 자기 lease를 놓고 host 배치는 떠난 runtime 것이라 비운다) 다른 runtime 기록은 `registration`을 내린다. 지운 타입 해제가 Busy면 lead의 retired 기록이 그 token을 쥐고 프레임 끝에 다시 해제한다.
- **합류:** 값 타입은 `AcquireValueType`으로 새 revision(새 선언 포함)을 확인하고 자기 기록·host 배치만 만든다(`registration` 거짓). 클래스는 lease를 쥐지 않고, 새 클래스는 lead가 잡은 공유 번호(`FindClass`)를 쓰며 버릴 때 놓지 않는다. TypeRegistry 단계에서는 새 revision lease만 얻는다(배치 대조는 lead가 했다). 지운 타입은 해제하지 않고 retired로만 둔다(lead가 바깥에서 나중에 해제한다).
- **끝 정리·로그:** 사슬 안 runtime은 거부·적용 로그와 끝 정리(`SettleReload` — 옛 revision·기록 놓기, Tick·Start 알림)를 하지 않는다. 공유 요청이 모두 확정한 뒤 runtime마다 끝 정리를 하고, 한 runtime이 놓은 옛 기록이 다른 runtime 기록이 쥔 옛 revision을 풀 수 있어(합류 runtime의 옛 클래스 기록이 lead의 옛 값 타입 revision을 쥔다) 놓은 것이 없을 때까지 회수를 되풀이한다. 로그는 요청이 한 줄(적용 합계 또는 거부 사유)을 남긴다.
- **혼자 하는 R2의 공유 거부 reason:** "'<경로>' is loaded by another runtime on the shared type registry; reload every runtime with ScriptTypeShare::ReloadModules".
- 시험(ScriptReload): `SharedFieldRevision`(두 runtime 필드 추가·되돌림, 혼자 하는 R2 거부), `SharedRegistrationMoves`(등록 runtime이 사슬 뒤 — lead가 넘겨받고, 두 떠나기 순서 모두 타입 해제), `SharedOrphanRevision`(등록 runtime이 떠난 뒤 둘, 다시 하나와 고아), `SharedRefusalKeepsAll`(합류 runtime의 VM 계획 거부 — 모두 이전 revision, 모듈 목록 검사), `SharedValueRevision`(struct 변경·삭제, enum 변경), `SharedAllocationFailures`(struct·클래스 R2 전수). 결과: ScriptReload 24, Script 343, Sparks 419 통과.
- 후속(리뷰 때 판단): 쓰던 struct를 지우는 R2는 옛 클래스 기록이 lease를 쥐어 해제가 늘 Busy로 미뤄지고 Error 로그가 남는다(EI6b4b2부터 — 혼자 하는 R2도 같다). 끝 정리에서 다시 해제되므로 동작은 맞다.
- 다음: EI6b6(모듈 목록 변경).

### 32.26 EI6b6 상세 — 모듈 목록 변경(개정 260)

2026-12-15 코드 확인:

- `ScriptRuntime::ReloadModules`·`ScriptTypeShare::ReloadModules`·`ScriptSession::ApplyPendingReload`는 경로 집합이 지금과 같아야 한다(다르면 InvalidArgument "the module list changed").
- 모듈 넣기는 `ScriptRuntime::AddModule`(host 클래스 ID → `LinkModule` → 지금 모듈과 `LinkImports` → VM `AddModule` → 목록 끝)과 `RegisterClasses`(공유 모듈 항목 만들기·합류, 클래스·enum·struct 등록, 탐침 대조, `registeredModules_` 끝)다. 떠나기(`LeaveModule`)는 맨 끝 모듈만 한다.
- VM 적용(`ApplyReload`)은 쌍(old·fresh 둘 다) 전제가 깊다(클래스·handler 대응, 저장소·연결·큐 교체). VM에는 모듈 빼기가 없다. 이전 revision은 `retired_`(후속·대응표)로 남고 `References`가 Keep 실행·큐가 닿는 동안 참이다.
- `ScriptSession`은 모듈마다 `@cvar` 변수를 등록한다(`ScriptCVarSupport::RegisterModule`·`DropModule`).

결정:

- **b6-D1 의미:** 요청 프로그램은 모듈 전체다. 새 프로그램에만 있는 경로는 추가, 지금만 있는 경로는 제거, 둘 다 있으면 지금 규칙(묶음·R1·R2)이다. 경로 반복·경로 없는 모듈은 InvalidArgument다. 추가·제거가 있으면 R2 경로이고 원자적이다(어디서든 실패하면 추가한 모듈을 되돌려 이전 그대로).
- **b6-D2 추가:** 추가 모듈은 묶음의 새 revision과 함께 링크한다(`LinkImports`의 linking — 추가 모듈이 바뀐 모듈을 import해도 새 revision에 묶이고, 바뀐 모듈이 추가 모듈을 import할 수 있다). 프로그램 순으로 host 클래스 ID·VM `AddModule`·모듈 목록 끝에 넣고 클래스를 등록한다(`RegisterClasses` — reload 안이라 탐침 대조는 하지 않는다, 32.8절). 묶음 준비 앞이다(바뀐 클래스가 추가 모듈의 struct·enum을 쓸 수 있다). 추가 모듈 클래스의 Sparks 기반이 같은 요청에서 등록 서명이 바뀌는 모듈의 클래스면 Unsupported다(옛 기반 schema로 등록된다 — 두 번에 나눠 reload). 뒤 단계가 실패하면 추가 모듈을 역순으로 되돌린다: `LeaveModule`(맨 끝 모듈) → VM `DropModule` → host 묶음·클래스 ID 자르기 → 목록에서 뺀다. 되돌리기 실패는 원인 로그와 Fatal이다.
- **b6-D3 제거:** 지울 모듈은 그 클래스 instance가 없어야 하고(host instance 표 — InvalidArgument "…has instances (they need a respawn)"), 남는 모듈(묶음 밖·새 revision·추가)이 import하거나 그 클래스를 Sparks 기반으로 쓰지 않아야 한다(VM 검사 — InvalidArgument). 그 클래스·선언 enum·struct는 R2 삭제와 같은 경로다(ReloadClasses의 지운 클래스·`ScriptValueRevision::removed` — 해제, Busy면 프레임 끝 재시도, 보유 기록 넘겨받기). 확정에서 기록 범위가 빈 모듈 항목(`registeredModules_`)을 지우고, 공유 모듈 항목은 제공 수를 줄이거나(합류) 지운다(lead — 고아는 넘겨받아 비었다), linked 모듈은 VM `RemoveModules` 뒤 retired로 옮긴다(VM이 참조하지 않으면 놓는다).
- **b6-D4 VM(SparksReload LC7d):** `CheckModuleRemoval(removing, bundle, reason)` — 계획 단계 검사(바꾸지 않는다): removing이 session 모듈이고 겹치지 않음, 붙은 instance의 클래스가 removing에 없음, removing 밖 session 모듈(묶음 옛 revision 제외)·묶음 새 revision이 removing을 import하거나 그 클래스를 `<경로>:Class` 기반으로 쓰지 않음. `ReserveModuleRemoval(count)`(이전 revision 기록 자리)과 `RemoveModules(removing)`(실패 없음 — session 목록에서 빼고 후속 없는 이전 revision 기록에 넣는다, Keep 실행이 import로 닿는 동안 `References`가 참). `DropModule(linked)` — 방금 더한 모듈 되돌리기(session이 목록 밖에서 참조하면 Fatal). 쌍 계획(`PlanReload`)은 그대로다(추가 모듈은 계획 전에 session 모듈이다).
- **b6-D5 공유 요청:** 새 경로는 공유 객체의 모든 runtime에 더한다(runtime은 프로그램 전체를 싣는다). 빠진 경로는 그것을 넣은 모든 runtime에서 뺀다. 추가 모듈 등록은 사슬 순 등록이라 첫 runtime이 공유 모듈 항목을 만들고 다음 runtime은 합류한다(기존 합류 — 등록 서명이 같다). 제거의 해제와 공유 모듈 항목 지우기는 lead(바깥 — 마지막에 확정)이고 합류는 자기 기록·제공 수만 바꾼다. b5-D1의 "program 모듈을 넣은 runtime이 없으면 InvalidArgument"는 없앤다.
- **b6-D6 ScriptSession:** 요청 프로그램의 추가·제거를 받는다. 묶인 runtime이 있으면 추가 모듈의 `@cvar`을 먼저 등록하고(runtime이 실패하면 뺀다) runtime 성공 뒤 제거 모듈의 `@cvar`을 뺀다. session 목록은 새 프로그램이 된다(묶이지 않은 동안 더한 끝 모듈 규칙은 그대로 — 등록 안 된 끝 모듈은 runtime에 넘기지 않는다). 공유 객체의 session들이 함께 하는 요청(공유 등록 R2·추가·제거)은 session 소유자 몫이다(EI6e — 공유 객체 단위 요청).
- **b6-D7 나눔:** EI6b6a = VM(b6-D4), EI6b6b = ScriptRuntime 추가·제거(b6-D1–D3, D5), EI6b6c = ScriptSession(b6-D6).
- **시험:** VM — 제거 검사 거부(instance·importer·기반·새 revision의 import·중복·session 밖), 제거 뒤 `References`(Keep 실행이 import로 닿으면 참, 끝나면 거짓), `DropModule`. ScriptRuntime — 모듈 추가(새 클래스 객체·추가 모듈이 바뀐 모듈 import·바뀐 클래스가 추가 모듈 struct 사용), 제거(타입 해제·retired 회수·instance 있으면 거부·남은 importer 거부), 추가와 거부되는 변경을 함께 하면 추가 모듈도 되돌림, 공유 요청 추가·제거(두 runtime·고아), 할당 실패 전수. ScriptSession — 추가·제거 요청 적용과 `@cvar` 등록·해제.

### 32.27 EI6b6a 구현 — VM 모듈 제거(개정 261)

2026-12-15 구현. b6-D4대로다(SparksReload 6절 LC7d·개정 15): `VmSession::CheckModuleRemoval`·`ReserveModuleRemoval`·`RemoveModules`·`DropModule`(`VmSessionModules.cpp`). 시험 `SparksVmReload_ModuleRemoval`·`DropModule`. 결과: Sparks 421 통과. 다음: EI6b6b(ScriptRuntime 추가·제거).

### 32.28 EI6b6b 구현 — ScriptRuntime 모듈 추가·제거(개정 262)

2026-12-15 구현. b6-D1–D3·D5대로이고, 구현하며 정한 것은 아래다(권장안으로 확정).

- **요청 검사(b6-D1):** 요청 모듈이 null이거나 경로가 없으면 "requested module N is missing or has no path", 경로가 겹치면 "module '<경로>' is requested twice", 지금 모듈에 경로가 없으면 거부다(모두 InvalidArgument). 이전의 "the module list changed" 거부는 없다. 추가·제거가 있는 요청은 모든 모듈이 클래스를 등록했어야 한다(아니면 Unsupported — 등록 범위 표가 모듈 표와 나란해야 한다).
- **추가(b6-D2 정정):** 추가 모듈이 같은 요청에서 등록 서명이 바뀌는(R2) 모듈의 선언을 하나라도 참조하면(`<경로>:` 참조 — 함수 import·타입·필드·이벤트·기반) Unsupported다("module '…' is added in the same reload that changes the registration of module '…' it uses; add it in a later reload"). 기반만 보던 설계를 넓혔다 — 추가 등록은 지금 등록(옛 값 타입 revision·새로 생길 선언 없음)을 보고 하므로 바뀌는 선언을 쓸 수 없다. R1 변경(본문만)은 된다: 추가 모듈은 묶음의 새 revision에 링크된다. 추가 모듈의 클래스 수는 보고 `addedClasses`에 더한다.
- **링크 대상:** 지울 모듈도 링크 대상에 둔다 — 그것을 부르는 모듈은 링크 실패 대신 VM 제거 검사가 이유("module X imports removed module Y")와 함께 거부한다.
- **VM 계획(b6-D4 정정 — SparksReload 개정 16):** 지울 모듈이 묶음 모듈을 import하면 VM 계획이 "묶음 밖 importer"로 거부했다. `PlanReload`에 removing을 더해 그 모듈을 판정에서 뺀다. 다시 빌드한 모듈이 없으면(추가·제거만) 계획·적용을 건너뛰고 공유 사슬의 다음 runtime을 바로 부른다.
- **지운 값 타입 해제:** R2 삭제·모듈 제거의 enum·struct 해제를 확정에서 하지 않고 끝 정리(`ReleaseRetiredValues`)로 미룬다(32.25절 후속 — 옛 클래스 기록·revision이 그 타입을 쥐어 확정 때는 늘 Busy였다). 끝 정리는 놓은 것이 없을 때까지 회수·클래스 기록·값 기록 놓기를 되풀이하고(해제 성공도 진행으로 본다 — 담긴 타입 해제가 풀린다), 그 뒤에도 해제를 기다리는 타입은 원인 Error 로그를 남기고 프레임 끝에 다시 해제한다(`LogHeldRetiredValues`).
- **확정:** 지운 모듈은 범위가 빈 `registeredModules_` 항목을 지우고(비지 않았으면 Fatal — 계약 위반), 공유 모듈 항목은 제공 수를 줄이거나 마지막이면 지우고, linked는 retired로 옮긴다. 보고에 `addedModules`·`removedModules`를 더하고 적용 로그에 싣는다.
- **공유 요청(b6-D5):** runtime마다 사슬 목록은 자기 모듈 중 프로그램에 있는 것 다음 어느 runtime에도 없는 새 경로(프로그램 순)다. 프로그램에 없는 자기 모듈은 그 runtime에서 지운다.
- **시험:** `ScriptReload_AddsModule`(같은 요청의 R1 Lib 새 revision을 부르는 추가 모듈, 클래스·struct 등록, 같은 목록 재요청은 변경 없음), `RemovesModule`(instance 거부·회수 뒤 클래스·struct 해제·retired 회수·다시 더하기, "still holds it" 로그 없음), `AddRollsBack`(거부되는 기반 변경과 함께 한 추가의 되돌리기 — 등록·host 묶음·클래스 ID, R2 모듈을 쓰는 추가 거부), `SharedModuleList`(두 runtime 추가·instance 거부·제거·다시 더하기), `ModuleListAllocationFailures`(추가·제거 전수). `RefusesOtherChanges`·`SharedRefusalKeepsAll`의 거부 문구를 새 규칙으로 바꿨다. VM `SparksVmReload_RemovingImporter`.
- **결과:** ScriptReload 29, Script 349, Sparks 422 통과. 다음: EI6b6c(ScriptSession 모듈 목록 변경).

### 32.29 EI6b6c 구현 — ScriptSession 모듈 목록 변경(개정 263)

2026-12-15 구현. b6-D6대로이고, 구현하며 정한 것은 아래다(권장안으로 확정).

- **요청 검사:** 경로 없는 요청 모듈("requested module N has no path")·겹친 경로("module '<경로>' is requested twice")·경로 없는 session 모듈은 InvalidArgument다. 이전의 "the module list changed" 거부는 없다.
- **새 목록:** runtime에 등록한 남는 모듈(지금 순서 — runtime 모듈 표와 같다) → 묶였으면 추가 모듈(프로그램 순 — runtime이 등록한다) → 등록하지 않은 남는 모듈과, 묶이지 않았으면 추가 모듈(프로그램 순 — 다음 묶기가 넣은 순서로 등록하므로 import 순이어야 한다). runtime에는 앞의 등록 부분만 넘긴다(그 밖의 지금 등록 모듈은 runtime이 지운다). runtime이 없으면 목록만 바꾸고 보고에 바뀐·추가·제거 수를 센다.
- **`@cvar` 거울(기존 결함 정정):** 거울(`FieldMirror`)은 모듈 bytecode 포인터를 쥐어 travel 재등록(`Reregister`)이 그것을 읽는다. 지금까지 R1·R2 reload는 거울을 옛 bytecode에 남겼다(옛 bytecode를 놓으면 끊긴 포인터). 이제 새 bytecode 등록 모듈(바뀐 것·묶였을 때의 추가)마다 링크 전에 `RegisterModule`(같은 이름·종류면 같은 번호)을 부르고, runtime이 거부하면 그 거울을 빼고, 성공하면 바뀌거나 지운 등록 모듈의 옛 bytecode 거울을 뺀다. 같은 이름·다른 종류면 그 오류(TypeMismatch 등 — 이전 목록)다.
- **적용 시점:** `@cvar` 등록에는 설정 World가 필요하다. `BindWorld`가 설정 World(`binding_`)를 둔 뒤 대기 reload를 적용하도록 순서를 바꿨다(travel 사이의 요청도 새 World 설정 문맥에 등록된다). 프레임 끝 적용은 묶인 World가 있다. 설정 문맥이 없는 World면 `@cvar`가 있는 새 bytecode 모듈은 `RegisterModule`의 WrongContext다.
- **공유 객체:** 공유 객체의 session들이 함께 하는 요청은 그대로 EI6e다(이 session의 runtime만 `ScriptRuntime::ReloadModules`).
- **시험:** `ScriptWorld_ReloadAddsAndRemovesModule`(묶인 추가·instance 거부·파괴 뒤 제거와 함께 한 R1), `ReloadModuleListUnbound`(runtime 없음 — 목록만, travel 사이 제거·다시 더하기 — 목록 끝 등록), `ScriptCVarField_ReloadModuleList`(추가 모듈 `@cvar` 등록, 다른 종류 거부, 새 bytecode 거울로 Sync, travel 사이 요청의 등록). `ReloadRefusalKeepsRevision`의 겹친 경로 문구를 바꿨다.
- **결과:** Script 352, Sparks 422 통과. EI6b6 끝. 다음: EI6c(R3 — instance 재생성).

### 32.30 EI6c 상세 — R3 instance 재생성(개정 264)

2026-12-15 코드·UE 확인:

- R3 모양(SL 12.4 — 기반 클래스 변경, 소유 component(`let`) 구성 변경, 엔진 객체 배치 변경)은 지금 ScriptRuntime 판정이 모두 Unsupported다(`R2SameBase`·`owned`·`HasSameObjectLayout`, 새 클래스의 소유 component도). instance가 없어도 거부한다. VM 계획은 instance가 있는 클래스의 기반 변경·삭제만 R3로 거부한다.
- `TypeRegistry::RegisterRevision`은 기반·subobject·배치가 다른 revision을 받는다(TR-D2 — instance 처리는 host). `ObjectRegistry::ReplaceRevision`은 엔진 배치가 같아야 한다(TR-D5 — 다르면 R3 재생성 대상).
- World에는 지연 생성(`SpawnActorDeferred` → 값 쓰기 → `FinishSpawning`)이 있다. 파괴 요청은 프레임 끝 4단계에 hook과 함께 정리된다. Core에는 객체 참조를 한꺼번에 바꾸는 기능이 없다.
- UE 5.8(로컬 5.8.4, `f45729c0`): `Editor/UnrealEd/Private/Kismet2/KismetReinstanceUtilities.cpp` — `ReplaceActorHelper`(2496행: 옛 root 변환 저장, `bDeferConstruction` spawn, 옛 Actor 이름 비키기), `UEngine::CopyPropertiesForUnrelatedObjects`(2621행 — 이름이 같은 속성 복사, 기본 subobject 포함), `FActorReplacementHelper`(1483행 — 붙은 Actor 떼기·root 변환·첨부 기록, `Finalize`·`ApplyAttachments` 1571·1680행 — 다시 붙이기), `FReplaceReferenceHelper::FindAndReplaceReferences`(256·3116행 — 옛→새 instance 표로 모든 객체의 참조를 바꾼다), 옛 Actor는 `EditorDestroyActor`(3026행). 즉 UE는 새 instance를 만들어 값·첨부를 옮기고 **모든 참조를 새 instance로 바꾼다**.

결정:

- **c-D1 의미:** R3 클래스(위 모양의 변경이 있는 클래스와 그 Sparks 파생)의 instance는 새 revision의 새 객체로 바꾼다. 순서(SL 12.4·UE): 값 보관(FieldId별 — 스크립트 필드는 쓰기 bit가 있는 것만, SL 보존 규칙) → 첨부 기록(부모·자식 Actor, root 상대 변환) → 옛 instance 정상 종료(Disable·Destroy hook)·VM Detach → (VM 적용·TypeRegistry 확정) → 새 revision 지연 생성(같은 Level·변환·owner·instigator, 영속 Entity Guid 유지) → 보관 값 덮기(FieldId·형식이 맞는 것, 아니면 손실 보고 — R2 변환 규칙) → 첨부 복원 → 참조 교체(옛→새 표) → `FinishSpawning`(Awake·Enable — Start는 다음 프레임, 이미 Start한 instance면 Start를 다시 부른다: SL 8.4 "재생성"은 새 생명이다). 같은 Actor graph(Actor와 그 소유 component)는 한 묶음이다.
- **c-D2 참조 교체(UE `FindAndReplaceReferences` 대응):** Core `ObjectRegistry::ReplaceReferences(map)` — 살아 있는 모든 객체의 참조 칸(객체 안 강·약 참조, 컨테이너 원소 — GC 참조 위치 표)과 객체 밖 저장소(ExternalFieldStorage의 참조 방문 연산 — host가 스크립트 필드를 방문)를 옛→새로 바꾼다. VM은 `RemapObjects(map)`로 instance 저장소·정지 실행 frame·큐 항목의 Ref 값을 바꾼다. 바꾼 칸은 Changed를 발행하지 않는다(reload 보존 규칙). 영속 Entity Guid가 같으므로 `SoftEntityId` 참조는 그대로 통한다.
- **c-D3 원자성:** 계획 단계(TypeRegistry·VM 계획 — 바꾸지 않는다)가 끝난 뒤에만 옛 instance를 종료한다. 종료 뒤 단계가 실패하면 옛 revision으로 같은 경로를 밟아 되살린다(보관 값·첨부·참조 교체 — 되살리기도 실패한 instance는 격리·보고). instance 하나의 Awake·Enable fault는 그 instance만 격리한다(SL 12.4 4).
- **c-D4 층:** ScriptRuntime이 판정·VM·TypeRegistry를 맡고, World 쪽 일(종료·지연 생성·첨부·`FinishSpawning`)은 재생성 관찰자(`SetRegenerationObserver` — ScriptWorld가 World마다 둔다, revision 관찰자와 같은 꼴)가 한다. 관찰자가 없으면(World 밖 runtime) instance가 있는 R3는 지금처럼 Unsupported다.
- **c-D5 실행 중 더한 component:** 클래스 소유 component는 새 revision subobject 표대로 새로 생긴다(Prefab 3.2절 표). 실행 중 `AddComponent`로 더한 component는 새 Actor로 옮긴다(Outer·첨부를 새 Actor로 — UE `ApplyAttachments`가 옮기는 자식과 같다). 삭제된 SubobjectGuid를 가리키던 prefab override는 Prefab 3.7절 고아 보존이다(c6).
- **c-D6 나눔:**
  - EI6c1 — ScriptRuntime: instance가 없는 클래스의 R3 모양 변경을 R2 경로로 받는다(새 revision 등록 — 교체할 객체가 없다). 새 클래스의 소유 component도 받는다. instance가 있으면 Unsupported 그대로(문구에 instance 수).
  - EI6c2 — Core: `ObjectRegistry::ReplaceReferences`·ExternalFieldStorage 참조 방문, VM `RemapObjects`.
  - EI6c3 — World: Actor 재생성 도우미(첨부 기록·복원, 지연 생성, 즉시 종료 — reload 경계의 파괴 정리).
  - EI6c4 — ScriptRuntime·ScriptWorld: 재생성 관찰자, 판정·종료·적용·생성·값 덮기·참조 교체 순서와 되살리기(c-D1·c-D3).
  - EI6c5 — 소유 component 구성 변경과 실행 중 더한 component 옮기기(c-D5).
  - EI6c6 — 편집 World 배치 instance(Prefab override 고아 보존, 편집기 undo·선택 — EI6f와 맞춘다).
- **시험:** c1 — instance 없는 기반 변경·소유 component 추가·배치 변경이 적용되고 새 객체가 새 revision, instance가 있으면 Unsupported·이전 revision. c2 — 객체 안·컨테이너·객체 밖·VM frame 참조 교체, 바뀌지 않은 칸, 할당 실패. c3·c4 — World Actor 기반 변경 reload 뒤 새 객체·값 보존(쓴 필드만)·첨부·참조, 되살리기, Awake fault 격리. c5·c6은 각 단계에서 정한다.

### 32.31 EI6c1 구현 — instance 없는 클래스의 R3 모양 변경(개정 265)

2026-12-15 구현. c-D6 EI6c1대로이고, 구현하며 정한 것은 아래다(권장안으로 확정).

- **c1-D1 판정:** 기반 변경·소유 component 구성(새 클래스 포함)·엔진 배치 변경은 옛 revision에 instance가 있을 때만 Unsupported다(문구 끝에 " while it has N live objects"). instance가 없으면 R2처럼 새 revision을 등록한다(`TypeRegistry::RegisterRevision` — TR-D2, 교체할 객체가 없다). 배치 비교는 instance가 있을 때만 하고, 합류 runtime은 자기 instance 객체의 lease로 본다.
- **c1-D2 소유 component:** 준비 모드도 펼친 subobject 표를 만든다(기반이 stage에 있으면 그 새 표 — 파생 표가 새 기반 표를 앞부분으로 싣는다). 초안 대조(`MatchDrafts`)는 새 revision이 VM session 모듈이 된 뒤의 재캡처 직후 한다(`MatchScriptComponentDrafts`). 대조 실패는 원인을 Error 로그로 남기고, 그 클래스 spawn은 subobject 기본값 hook이 "has no captured construction" 원인 로그 뒤 InvalidArgument로 거부한다(인자 없이 만들지 않는다 — 조용한 대체 금지).
- **c1-D3 클래스 순서:** 새 클래스는 모듈 범위 끝에 들어간다. 이미 있던 클래스가 새 클래스를 기반으로 삼게 되면 기반이 파생 뒤에 놓여 역순 해제(`LeaveModule`)가 기반을 먼저 해제하려다 Busy가 된다 — 확정 뒤 새 클래스를 그 첫 파생 앞으로 옮긴다(할당 없는 회전).
- **시험:** `ScriptReload_R3WithoutInstances`(instance 없는 기반 변경 — 새 기반 클래스 추가, 새 revision으로 spawn·Tick, instance가 생긴 뒤 되돌리기는 instance 수와 함께 Unsupported·이전 revision), `ScriptOwnedComponent_ReloadWithoutInstances`(소유 component 추가와 새 소유 클래스 — subobject 표·참조 칸 수·생성 인자 재생, instance가 생긴 뒤 소유 component 변경은 Unsupported).
- **결과:** Script 354, Sparks 422 통과. 다음: EI6c2(Core `ReplaceReferences`·VM `RemapObjects`).

### 32.32 EI6c2 상세 — 참조 교체(개정 266)

2026-12-15 코드·UE 확인:

- 참조자 찾기는 있다: `ObjectRegistry::FindStrongReferrers`(강한 간선 수 — GC 방문), `CollectStrongReferrers`(EditObjects, 편집 데이터 — 최상위 ObjectRef·ObjectRefArray·ObjectRefMap 필드 대응, 그 밖은 모양 None), `UndoReferenceValue::NullTargets`(기록의 handle 끊기), `ApplyUndo`(강제 되쓰기 — ReadOnly 포함, 필드 통지, 대상별 결과는 관찰자 `OnUndoApplied`로만). Strata 삭제의 `TransactionHistory::CutStrongReferences`가 이 셋을 묶는다.
- 참조 위치 표(`ReferenceLayout`)는 Single·Array만 싣고 Map·struct 안은 Trace에 남는다 — 일반 교체에 쓸 수 없다. `WeakObjectRef`는 handle 값이고(GC가 보지 않는다) 찾기 API가 없다.
- Sparks 스크립트 필드의 객체 참조는 객체 밖 저장소(VM instance 저장소의 Ref 칸)에 있다.
- UE 5.8: `FArchiveReplaceObjectRef`(`CoreUObject/Public/Serialization/ArchiveReplaceObjectRef.h`)가 리플렉션 직렬화로 객체의 모든 `UObject*`(약한 참조 포함)를 바꾸고, reinstancing(`KismetReinstanceUtilities.cpp` — UnrealEd 모듈)은 에디터 전용이다. 바꾼 뒤 `FCoreUObjectDelegates::OnObjectsReplaced`로 편집기가 갱신한다.

결정:

- **c2-D1 층(c-D2 정정):** 참조 교체는 `ObjectRegistry` 멤버가 아니라 EditObjects 함수 `ReplaceReferences`다(편집 데이터 빌드 — UE reinstancing이 에디터 전용인 것과 같다). 편집 데이터가 없는 빌드에서 instance가 있는 R3는 Unsupported 그대로다(c4 판정).
- **c2-D2 기록 교체 연산:** `UndoReferenceValue::NullTargets(match)`를 `ReplaceTargets(replace)`로 일반화한다 — `replace(user, handle)`가 돌려준 handle로 바꾸고 바뀐 수를 낸다(null을 돌려주면 끊기). Map 연산표 `nullMatching`은 `replaceMatching`이다(키는 그대로). Strata 끊기는 대상이면 null을 돌려주는 replace다.
- **c2-D3 대상별 결과:** `ApplyUndo`에 선택 출력 `Span<ErrorCode> results`를 더한다(비었거나 대상 수와 같아야 한다 — 다르면 InvalidArgument). 쓴 대상은 None, 준비 실패는 그 오류다.
- **c2-D4 `ReplaceReferences(registry, access, replacements, filter, user, outcome)`:**
  1. 검사: 빈 목록, null handle, 옛 handle 중복, 옛 = 새, 새 handle이 옛 집합에 있음은 InvalidArgument다.
  2. `CollectStrongReferrers(옛 집합)`. owner가 옛 집합이면 뺀다(곧 사라진다). `filter(user, owner, field)`가 거짓이면 뺀다(World 장부 간선 — Level `actors` 등은 재생성이 따로 맞춘다). 객체 밖 필드(`RuntimeFieldOps::external`)는 Core가 바꾸지 않고 `outcome.externalFields`로 센다(host 교체 — Sparks는 VM `RemapObjects`, c2b).
  3. 남은 항목에 모양 None이 있으면 아무것도 쓰지 않고 Unsupported다(owner를 Warning 로그로 남긴다 — 끊지 못한 참조를 남긴 채 바꾸지 않는다).
  4. owner마다 필드 기록(`CaptureUndoReferences`) → `ReplaceTargets`(정렬 표 이진 검색) → 바뀐 필드만 대상으로 `ApplyUndo` 한 번(ReadOnly·Required 포함 강제 되쓰기 — 새 handle은 null이 아니다).
  5. 대상별 실패가 있으면 쓴 대상을 같은 기록으로 다시 `ApplyUndo`해 되돌리고(기록은 적용 전 내용을 담는다) 첫 오류로 실패한다. 되돌리지 못한 owner는 Error 로그와 `outcome.unreverted`다.
  6. `outcome`: 쓴 owner·필드·바꾼 handle 수.
- **c2-D5 통지(c-D2 정정):** 바꾼 필드는 `ApplyUndo`대로 필드 통지와 관찰자 `OnUndoApplied`(origin Undo)가 나간다. 참조 대상이 실제로 바뀌었으므로 handle을 쥔 관찰자(편집기 패널·바인딩)가 갱신해야 한다(UE `OnObjectsReplaced`와 같은 목적). reload 보존 규칙(Changed 없음)은 값을 그대로 옮기는 경우다. 기록부(`TransactionHistory`)는 자기 적용이 아닌 결과를 무시하고 문서는 dirty를 센다.
- **c2-D6 VM `RemapObjects`(c2b):** VM이 쥔 객체 참조(instance 저장소의 Ref 칸, 정지 실행 frame, 실행 큐·대기 항목)를 옛→새 VM handle 표로 바꾼다. 상세는 c2b에서 정한다.
- **c2-D7 약한 참조(c2c):** `WeakObjectRef`(단일·컨테이너 원소·struct 멤버)도 바꾼다(UE `FArchiveReplaceObjectRef`와 같다). 찾기는 살아 있는 객체의 필드 형식에 약한 참조가 있는 것만 읽는다. 상세는 c2c에서 정한다.
- **나눔:** EI6c2a — Core(`ReplaceTargets`·`ApplyUndo` 대상별 결과·`ReplaceReferences` 강한 참조), EI6c2b — VM `RemapObjects`, EI6c2c — 약한 참조.
- **시험(c2a):** Single·Array·Map 교체, 옛 집합 owner 제외, filter, 모양 None이면 Unsupported·불변, 검사 오류, 새 대상 타입이 기대 타입이 아니면 실패·되돌림, ReadOnly 필드, 통지, `ApplyUndo` 대상별 결과 길이 검사. Strata 끊기 시험은 `ReplaceTargets`로 바꾼다.

### 32.33 EI6c2a 구현 — Core 참조 교체(개정 267)

2026-12-15 구현. c2-D1–c2-D5대로이고, 구현하며 정한 것은 아래다(권장안으로 확정).

- **API(`Object/EditObjects.h`):** `ObjectReplacement{from, to}`, `ReferenceReplaceOutcome{owners, fields, handles, externalFields, unreverted}`, `ReferenceFieldFilter(user, owner, field)`, `ReplaceReferences(registry, access, replacements, filter, user, outcome)`(`Private/EditReplaceReferences.cpp`, 로그 범주 `Object.Replace`). outcome은 호출마다 비우고 성공이면 채운다(실패면 unreverted만).
- **거르기 순서:** from 집합 owner → 모양 None(Warning 로그, 모두 모은 뒤 Unsupported) → filter → 객체 밖 필드(셈만). 모양 None은 필드가 없어 filter가 거를 수 없다.
- **고정:** 적용·되돌리기 동안 from·to를 `TryPin`한다(관찰자 안의 수집이 되돌리기 대상을 회수하지 않게 — 살아 있지 않은 handle은 건너뛴다).
- **바뀐 이름(하위호환 없음):** `UndoReferenceValue::NullTargets` → `ReplaceTargets`, `ReferenceStageOps::nullMatching` → `replaceMatching`, Strata 끊기(`TransactionHistory`)의 match는 null을 돌려주는 replace(`CutInTargets`)다. RocksStrata 15·17장 표기를 맞췄다.
- **시험(`StrongReferrerTests.cpp`):** `ReplaceReferences_ReplacesTopLevelFields`(Single·ReadOnly·Array·Map 값, 통지 한 묶음, 남은 참조 없음, 다시 부르면 무동작), `SkipsReplacedOwnersAndFiltered`(from 집합 owner·filter), `RefusesUnsupportedAndInvalid`(정적 배열 간선 Unsupported·불변, 검사 오류 다섯), `FailedOwnerRevertsWritten`(모든 owner TypeMismatch면 되돌리기 없음, encode 고정 owner만 실패하면 다른 owner를 되돌림 — 통지 둘, `ApplyUndo` 대상별 결과 길이 검사). 끊기 시험은 `UndoReferences_ReplaceTargetsCutsAndRestores`다.
- **결과:** EngineTests `ReplaceReferences` 4·`StrongReferrers` 3·`UndoReferences` 6·`Undo` 26·`Edit` 370, EditorTests `TransactionStep` 19·`StructuralEdit` 36·`Transaction_` 16 통과. 다음: EI6c2b(VM `RemapObjects`).

### 32.34 EI6c2b 상세 — VM `RemapObjects`(개정 268)

2026-12-15 코드 확인: `VmSession::VisitRefValues`(29.5절 a1-D5)가 session이 쥔 Ref 값을 모두 방문한다 — instance 필드, 정지 실행의 레지스터, 로드 대기 결과, 발행 큐·native 수신함 인자, 보관한 반환 값(bank를 몰라 보수적으로 Ref로 본다), 그 버퍼 안의 Ref. 발행자 handle을 key로 쓰는 자리는 따로다: 연결 표(`Connection::publisher` — instance 필드 경로를 `Connect`가 풀어 만든다, 엔진 Event면 host 연결 통지), 청취 수(`listeners_`), 이벤트 대기(`Wait::publisher` — host 통지·청취 수), 큐·수신함 항목의 발행자, 정지 실행의 재진입 key(`Suspended::publisher`).

결정:

- **c2b-D1 API:** `VmSession::RemapObjects(Span<const VmObjectRemap> remaps, VmRemapReport& report)` — `VmObjectRemap{from, to}`는 host의 VM 객체 값이다. 검사: 실행 중 WrongContext, 닫힌 session ShuttingDown, 빈 목록·0·대기 handle(`IsVmWaitHandle`)·from = to·from 중복·to가 from 집합이면 InvalidArgument(아무것도 바꾸지 않는다). 정렬 사본 할당 실패는 OutOfMemory(불변).
- **c2b-D2 값:** `VisitRefValues`가 방문하는 자리의 Ref 값을 제자리에서 바꾼다(버퍼 안 포함 — 같은 버퍼를 여러 곳이 공유해도 표가 to ∉ from이라 두 번 바꿔도 같다). 보관한 반환 값의 scalar slot은 bank를 몰라 바꾸지 않는다(직전 호출의 결과 — host가 호출 직후 읽는다, 버퍼는 자기 형식을 알아 바꾼다). 캡처한 초기값(host가 쥔다)은 정적 `RemapInitialRefValues(values, remaps)`로 바꾼다.
- **c2b-D3 발행자 key:** 연결·이벤트 대기의 발행자를 바꾼다(전달 순번 유지). host가 묶은 엔진 Event(binding ≠ 0, 대기는 `noticed`)면 새 발행자 연결 통지(`OnEventConnected`)를 먼저 내고 성공하면 옛 발행자 해제 통지를 낸다(연결 통지 실패는 그 오류로 멈춘다 — 아래 c2b-D5). 청취 수는 옛 발행자에서 빼고 새 발행자에 더한다. 큐·수신함 항목의 발행자(이미 발행된 이벤트 — 같은 논리 객체가 냈다)와 정지 실행의 재진입 key도 바꾼다.
- **c2b-D4 경로 다시 풀기·Changed 없음:** 값과 발행자를 바꾼 뒤 붙어 있고 켜진 instance마다 `Connect`로 handler 경로를 다시 푼다(지우기를 모두 한 뒤 더하기 — `EndFragment`와 같은 두 단계). 남은 발행자의 연결은 순번을 지킨다. 값 교체는 쓰기가 아니므로 `Changed`를 발행하지 않고 `on A.B.Changed`의 다시 연결 뒤 한 번 전달(SL 5.3절)도 없다(reload 보존 규칙 — 같은 논리 객체다).
- **c2b-D5 실패:** 검사·정렬 뒤의 값 교체는 실패하지 않는다. host 연결 통지·경로 다시 풀기의 실패(할당)는 그 오류이고 그때까지 바꾼 것은 남는다 — 호출자(c4)가 뒤집은 표로 다시 불러 되돌린다(c-D3).
- **c2b-D6 보고:** `VmRemapReport{values, connections, waits, items}`(바꾼 Ref 값 수, 발행자를 바꾼 연결·대기·큐 항목 수).
- **시험:** golden `Run/Remap.run`(새 지시 `remap #a -> #b, ...` — 보고를 적는다): instance 필드·배열·Map·struct 안 값, 정지 실행 레지스터(재개 뒤 새 값), 필드 경로 연결이 새 발행자에서 전달(옛 발행자는 전달 없음)·순번, `Changed` 없음, 이벤트 대기가 새 발행자의 발행으로 끝남, 큐에 남은 옛 발행자 항목 전달, 검사 오류. 단위 시험: 엔진 Event 연결·대기의 host 통지 순서와 통지 실패, 초기값 교체, 실행 중 WrongContext.

### 32.35 EI6c2b 구현 — VM `RemapObjects`(개정 269)

2026-12-15 구현(`SparksVm/Private/VmSessionRemap.cpp`, 선언 `VmSession.h`). 32.34절에서 바뀌거나 더한 것:

- **검사 추가:** to 중복도 InvalidArgument다(두 객체를 하나로 합치면 되돌리는 표가 없다). 값을 바꾸기 전에 session이 쥔 Map·Set 버퍼의 Ref key가 교체로 겹치는지 본다 — 기존 key 또는 같은 버퍼의 다른 key와 겹치면 InvalidArgument이고 아무것도 바꾸지 않는다. reload 적용 중(`deferEventRemovals_` — 지우기 미룸)은 Busy다. key를 바꾼 Map·Set 버퍼는 제자리에서 hash 자리를 다시 짠다(`detail::VmContainerReindex`).
- **native 대기 수:** native 수신함 항목 수를 발행자별로 세는 표(`nativePending_` — `HasNativeItems`)도 발행자 key다. 바꾸기 전에 자리를 잡고(실패는 OutOfMemory, 불변) 항목 발행자를 바꾼 뒤 수를 새 발행자로 옮긴다. 이것이 빠지면 옛 발행자 key로 수를 줄이다 Fatal(underflow)이었다.
- **청취 수:** 빼고 더하는 대신 연결·대기를 옮긴 뒤 `RecountListeners`로 다시 센다(통지 실패로 멈춰도 그때까지 옮긴 만큼 맞다).
- **초기값:** `Result<uint32> RemapInitialRefValues(VmInitialValues&, Span<const VmObjectRemap>) const` — Ref 값, 초안 쓰기 중 Ref bank 자리(Scalar 쓰기 값은 둔다), 그 버퍼 안의 Ref를 바꾸고 바꾼 수를 돌려준다(같은 검사).
- **golden 지시:** `remap #a=#b #c=#d …`(최대 8쌍, `#0`은 0) — `ok (values N, connections N, waits N, items N)` 또는 `error <Code>`. 출력기 결함 하나를 함께 고쳤다: struct 필드 slot을 다시 계산할 때 객체와 그 `T?`를 Scalar bank로 세어 `Array<Pair>` 안 `First: Box?`가 `dead#0`·쓰레기 수로 나왔다 — 이제 Ref bank다(VM 배치는 맞았다, `Visit.run`은 refs만 봐서 드러나지 않았다).
- **시험:** golden `Run/Remap.run` — 필드·배열·Map 값과 key·struct 멤버 교체, 정지 실행 레지스터(재개 뒤 새 값이 필드로), 필드 경로 연결이 새 발행자로(옛 발행자 전달 없음, `Changed` 없음, 경로 값 변경의 `Level.Changed`는 새 발행자에서), 이벤트 대기가 새 발행자의 발행으로 끝남, 검사 오류 여섯(같은 값·0·연쇄·to 중복·Map key 충돌·from 중복 — refs 불변). 단위(`ScriptSessionEventTests.cpp`): `ScriptSession_RemapObjectsMovesEngineEvents`(host 연결 통지 순서·청취 수·수신함 항목과 native 대기 수, 통지 실패 OutOfMemory 뒤 뒤집은 표로 되돌림, native 안 WrongContext, 검사 오류), `RemapObjectsMovesEventWait`, `RemapInitialRefValues`.
- **결과:** EngineTests `ScriptSession_Remap` 3·`SparksConformance_RepositoryCorpusPasses`·`Sparks` 422·`Script` 357 통과. 다음: EI6c2c(약한 참조).

### 32.36 EI6c2c 상세 — weak 참조 교체(개정 270)

2026-12-15 코드 확인: `WeakObjectRef`는 GC 간선이 아니라(생성 Trace가 방문하지 않는다) `FindStrongReferrers`·`CollectStrongReferrers`로 보이지 않는다. 살아 있는 객체 전체를 나열하는 공개 API도 없다. weak가 올 수 있는 자리는 성질 표(`ValueKindProperties` — 필드·Array 원소·정적 배열 원소·Map 값, struct 멤버)이고 Set 원소·Map 키·Optional 단일 값에는 올 수 없다. 값 상자(`DetachedValue` — `CaptureUndoValue`가 메모리 값을 분리, getter 없음)는 weak를 담을 수 있고 `AcceptReadOnlyWrites`로 ReadOnly 자리도 쓸 수 있으며, 경로 연산(`PathCount`·`PathReadKeys`·`PathIsOptionalSet`·`PathReadInstancedType`·`PathRead`·`PathWrite`)이 상자 위에서도 된다. struct의 weak 포함 여부는 `StructView::ContainsWeakReference`다. UE 5.8 `FArchiveReplaceObjectRef`는 직렬화로 weak(`FWeakObjectPtr`)까지 바꾼다.

결정:

- **c2c-D1 범위:** `ReplaceReferences`가 강한 참조와 함께 weak 참조도 바꾼다(호출 하나 — 같은 owner의 강한 참조 필드 기록과 weak를 담은 필드의 값 기록이 한 `UndoTarget`이다). weak 자리는 최상위 필드, Array·정적 배열 원소, Map 값, struct 멤버(값 struct·`Optional<struct>`·struct 원소·Map struct 값·`InstancedStruct` 내용 — 재귀)다.
- **c2c-D2 찾기:** 새 `ObjectRegistry::CollectObjects(access, out)` — `FindStrongReferrers`와 같은 슬롯 순회(생성 트랜잭션 진행 중 Busy, 처리 표시 아래)로 살아 있고 GC cutoff가 아닌 객체를 슬롯 순서로 out 끝에 붙인다(실패하면 out은 호출 전 길이). `ReplaceReferences`는 객체마다 타입 lease로 weak를 담을 수 있는 최상위 필드만 본다: 값·원소 종류가 weak, 값·원소 struct가 `ContainsWeakReference`, `InstancedStruct` 값·원소(내용 타입은 값마다 본다). 이벤트 필드와 객체 밖 필드(Sparks — 언어에 weak 타입이 없다)는 보지 않는다. from 집합 owner와 filter가 거른 필드는 둔다.
- **c2c-D3 기록과 교체:** 후보 필드를 `CaptureUndoValue`로 상자에 분리하고 `AcceptReadOnlyWrites`를 켠 뒤 상자 위 경로 연산으로 weak 자리를 돌며 값이 from이면 `PathWrite`로 to를 쓴다(대상 생존·기대 타입 검사 — 기대 타입이 아니면 그 오류(TypeMismatch)로 실패하고 객체에는 아무것도 쓰지 않는다). 바뀐 상자만 그 owner의 `UndoTarget` fields·values로 들어가 강한 참조 기록과 함께 `ApplyUndo` 한 번이다(필드 통지·`OnUndoApplied`, 대상별 실패의 되돌리기 — c2-D4·D5와 같다). 바뀌지 않은 상자는 버린다.
- **c2c-D4 기록할 수 없는 필드:** 강한 참조를 담은 struct 필드(참조 struct·StructRefArray — `CaptureUndoValue` Unsupported)는 살아 있는 객체 위 경로 읽기로 weak 자리를 보고 from을 가리키면 Warning 로그와 Unsupported다(아무것도 쓰지 않는다 — c2a 모양 None과 같은 규칙).
- **c2c-D5 보고:** `ReferenceReplaceOutcome`에 `weakHandles`(바꾼 weak 수)를 더한다. owners·fields·handles는 강한·weak 합이다.
- **시험(`StrongReferrerTests.cpp`, fixture `WeakObjectRefFixture.h`):** 최상위 weak(기대 타입·Object), struct 멤버, `Array<WeakObjectRef>`, struct 안 배열의 struct 원소, `Optional<struct>`, Map struct 값, `InstancedStruct`·그 배열, struct 정적 배열, ReadOnly weak, 강한·weak가 함께인 owner(한 통지 묶음), from 집합 owner·filter 제외, 기대 타입이 아닌 to는 TypeMismatch·불변, 다른 대상 weak는 그대로, `CollectObjects`(슬롯 순서·생성 중 Busy).

### 32.37 EI6c2c 구현 — weak 참조 교체(개정 271)

2026-12-15 구현. 32.36절대로다:

- **ObjectRuntime:** `ObjectRegistry::CollectObjects`(`ObjectRegistryReferrers.cpp` — `FindStrongReferrers`와 같은 처리 표시·Busy 규칙의 슬롯 순회). weak 단계는 `Private/EditReplaceWeak.cpp`(내부 헤더 `EditReplaceWeak.h` — `detail::CollectWeakEdits`, 교체 표 조회 `detail::FindReplacement`)다: 객체 타입 lease로 weak를 담을 수 있는 최상위 필드를 고르고(`MayHoldWeakReference`), `CaptureUndoValue` 상자에 `AcceptReadOnlyWrites`를 켠 뒤 경로 순회기(`WeakReferenceWalker` — 단계 배열과 Map key wire를 상한만큼 미리 잡아 key view가 옮겨지지 않는다)가 struct 멤버·배열·정적 배열 원소·Map 값·`Optional<struct>`·`InstancedStruct` 내용으로 내려가 weak가 from이면 `PathWrite`로 to를 쓴다. `CaptureUndoValue`가 Unsupported인 필드는 객체 위에서 같은 순회로 세기만 하고 from을 가리키면 Warning·Unsupported다.
- **`ReplaceReferences`:** 강한 항목(CollectStrongReferrers 순서)과 weak 항목(CollectObjects 순서)이 모두 owner 슬롯 순서라 합쳐 가며 owner마다 `UndoTarget` 하나(값 기록 fields·values + 참조 기록)를 만든다. weak 수집은 강한 참조 기록보다 먼저 끝나므로 weak 검사 실패(TypeMismatch·Unsupported)는 아무것도 쓰지 않는다. 결과에 `weakHandles`를 더했다(`fields`·`handles`는 합).
- **fixture:** `WeakObjectRefFixture.h`에 강한 참조와 weak를 함께 담은 struct `WeakMixedLink`와 그 필드를 가진 `WeakMixedHolder`(c2c-D4 시험)를 더하고 안정 ID를 등록했다.
- **시험(`ObjectRuntime/Tests/WeakReplaceReferenceTests.cpp` — 32.36절의 `StrongReferrerTests.cpp`에서 파일을 나눴다):** `WeakReplace_CollectObjectsListsLiveInSlotOrder`(슬롯 순서·out 앞 내용 유지·생성 중 Busy·불변), `ReplacesEveryWeakPosition`(WeakHolder·WeakNestHolder·WeakRestoreHolder의 weak 13개와 강한 1개, owner 3·필드 13·통지 한 묶음·다른 대상 불변·재호출 무동작), `TypeMismatchFilterAndDoomedOwner`(기대 타입 밖 to TypeMismatch·강한 참조 포함 불변, from 집합 owner 제외, filter), `MixedStructFieldIsUnsupported`(혼합 struct의 weak가 from이면 Unsupported·다른 owner도 불변, 아니면 통과).
- **결과:** EngineTests `WeakReplace_` 4·`ReplaceReferences` 4·`StrongReferrers` 3·`UndoReferences` 6·`Edit` 370·`Weak` 42·`Reflection` 106·`Metadata` 14·`TypeRegistry` 10 통과. 같은 확인 중 `RemoteImage_UiPresenterProbeRegistration` 실패(process probe 등록 33개 > 상한 32)를 찾아 상한을 64로 올렸다(06283e4e5). 다음: EI6c3(World 재생성 helper).

### 32.38 EI6c3 상세 — World Actor 재생성 도우미(개정 272)

2026-12-15 코드 확인: World에는 지연 생성(`SpawnActorDeferred` — `SpawnParams`의 level·root 상대 transform·owner·instigator·`entityGuid` 이어받기, Actor는 이름 없이 만든다)과 `FinishSpawning`이 있고, 파괴 요청(`DestroyActorFor`)은 Entity 색인에서 바로 빼고 hook 정리는 프레임 끝(`FlushDestroyRound` → 비공개 `DestroyActorNow` — EndPlay 관찰·프레임워크 EndPlay·Disable·Destroy hook·등록 해제)이다. 파괴 정리의 `SceneComponent::DetachForDestroy`는 자식을 상대 값 그대로 루트로 만든다(월드 위치가 바뀐다). 부착 기록 되쓰기는 `SceneComponent::RestoreAttachment(parent, socket, relative, index)`다. UE 5.8 `ReplaceActorHelper`(`KismetReinstanceUtilities.cpp` 2496행)는 옛 Actor의 level·owner·instigator·ActorGuid·이름으로 `bDeferConstruction` spawn하고, `FActorReplacementHelper`(1483행)는 붙은 자식 Actor를 KeepWorld로 떼고 옛 root의 부모·socket을 기록해 `ApplyAttachments`(1680행)에서 부모(재생성됐으면 새 instance)에 다시 붙이고 자식 Actor를 새 root에 KeepWorld로 붙인다.

결정:

- **c3-D1 기록(`World/ActorRegeneration.h` — `ActorRegenerationRecord`):** 옛 Actor·타입·level·Entity Guid·owner·instigator·켜짐(`IsEnabled`), root(옛 root component)와 그 상대 transform, root의 부모 component·socket·부모 자식 목록 안 자리, 그리고 이 Actor의 component에 붙은 **다른 Actor의 component**(자식 Actor root 등)마다 (자식, 옛 부모 component, socket, 상대 transform, 자리)다. 같은 Actor 안의 부착은 새 revision의 선언 subobject 표가 만들고(c5가 실행 중 더한 component를 옮긴다) 기록하지 않는다.
- **c3-D2 `World::CaptureActorRegeneration(actor, record)`:** 읽기다. 오류: 이 World의 Actor가 아니면 StaleHandle, 파괴 대기 Destroyed, `FinishSpawning` 전(Constructed) InvalidArgument, 할당 OutOfMemory(record는 비워진다).
- **c3-D3 `World::EndActorsForRegeneration(actors)` — 즉시 종료(reload 경계의 파괴 정리):** Tick·hook 안이면 Busy, 목록의 Actor가 이 World의 파괴 대기가 아닌 Actor가 아니면 그 오류(StaleHandle·Destroyed)이고 둘 다 아무것도 바꾸지 않는다. 그 뒤 목록 순서로 Actor마다: 다른 Actor의 component가 붙은 자식은 KeepWorld로 떼고(UE와 같다 — 종료 동안 월드 위치를 지킨다), 파괴를 요청하고(이유 Destroyed — UE 재생성도 Destroyed다, Entity 색인에서 빠진다) 그 Actor만 바로 정리한다(프레임 끝 정리와 같은 hook 순서, 파괴 큐에서 뺀다). 끝나면 같은 Entity Guid로 새 Actor를 만들 수 있다.
- **c3-D4 `World::SpawnActorForRegeneration(type, record)`:** `SpawnActorDeferred(type, {level, entityGuid})`다(Constructed — hook 없음). transform은 넘기지 않는다(개정 273 정정 — Spawn transform은 클래스 root 상대 값과 곱하고 root에 부모가 있으면 월드 값으로 보고 상대 값을 다시 계산해 기록한 상대 값이 바뀐다. c3-D5가 root에 그대로 되쓴다). owner·instigator·transform·부착은 같이 재생성되는 Actor가 아직 없을 수 있어 c3-D5가 맡는다. 오류는 `SpawnActorDeferred`와 같다(옛 Actor를 끝내지 않았으면 Entity가 겹쳐 AlreadyExists).
- **c3-D5 `World::RestoreActorRegeneration(actor, record, remap, user)`:** Constructed인 새 Actor에 기록을 되쓴다. `remap(user, old)`은 같은 재생성 묶음의 옛 → 새 객체(Actor·component)를 돌려준다(묶음 밖이면 그대로). owner·instigator는 옮겨서 `SetOwner`·`SetInstigator`, 꺼져 있었으면 `SetEnabled(false)`, 새 root는 옮긴 부모(없으면 null — 뗀 채, 상대 값이 월드 값)에 `RestoreAttachment(부모, socket, 상대 transform, 자리)`로 둔다(옛 root가 없었으면 새 root는 클래스 기본값 그대로). 자식 항목은 자식이 묶음 안이면(그 Actor의 기록이 맡는다) 건너뛰고, 아니면 옛 부모 component를 옮긴 component(묶음에 없으면 새 root — UE와 같다, 새 root도 없으면 Warning 뒤 떼어 둔 채)에 `RestoreAttachment`로 다시 붙인다. 오류: Constructed가 아니면 InvalidArgument, 각 연산의 오류(그때까지 쓴 것은 남는다 — 호출자 c4가 새 Actor를 끝내 되돌린다).
- **c3-D6 시험(`World/Tests/WorldActorRegenerationTests.cpp`):** 부모 Actor에 socket으로 붙고 자식 Actor가 둘째 component에 붙은 Actor를 기록·즉시 종료(hook 순서·Entity 해제·자식 월드 위치 유지)·같은 Entity로 지연 생성·되쓰기(부모·socket·자리, 자식 상대 transform·옛 component 대응·묶음 밖 root 대체, owner·instigator 옮김, 꺼짐)·`FinishSpawning`, 함께 재생성되는 부모, 검사 오류(남의 Actor·파괴 대기·Constructed 기록·hook 안 Busy — 모두 불변).

### 32.39 EI6c3 구현 — World Actor 재생성 도우미(개정 273)

2026-12-15 구현. 32.38절대로다(c3-D4·D5는 transform 처리를 정정했다):

- **공개 형:** `World/ActorRegeneration.h` — `ActorRegenerationRemap`(`ObjectHandle (*)(void*, ObjectHandle) noexcept`), `ActorChildAttachment`(child·parent·socket·relative·index), `ActorRegenerationRecord`(이동만, `Clear`). World.h에 네 함수를 선언했다(`DestroyActor` 뒤 "Actor 재생성" 묶음).
- **`WorldActorRegeneration.cpp`:** `CaptureActorRegeneration`은 타입을 Registry type lease(`Id`)로, 자식은 World 장부의 component 목록 순서로 각 SceneComponent의 자식 목록을 먼저 옮겨 두고(빌린 부모를 쥔 채 자식을 빌리지 않는다) 소유 Actor가 다른 것만 기록한다(SceneComponent가 아닌 component는 TypeMismatch로 건너뛴다). `EndActorsForRegeneration`은 검사 뒤 `HookScope`·`ChangeWindow`(프레임 끝 정리 round와 같이 hook의 활성 전환은 끝에 적용) 안에서 Actor마다 다른 Actor 자식을 `Detach(KeepWorld)`(실패하면 원인 Warning — 정리의 상대 값 유지로 남는다), `DestroyActorFor(Destroyed)`, `DestroyActorNow`, 파괴 큐에서 그 항목을 뺀다. 목록의 중복은 한 번만 끝낸다(둘째는 장부에 없어 건너뛴다). `SpawnActorForRegeneration`은 `{level, entityGuid}`만 넘긴다. `RestoreActorRegeneration`은 remap이 없으면 InvalidArgument이고, owner·instigator는 null이 아닐 때만 쓴다.
- **시험(`World/Tests/WorldActorRegenerationTests.cpp`):** `ActorRegeneration_EndSpawnRestoreRoundTrip`(부모 socket "Grip"·자식 Actor 둘 — root에 "Pin"·둘째 component에, 기록 내용, 즉시 종료의 Disable → Destroy hook·Entity 해제·자식 월드 위치 유지, 같은 Entity 지연 생성, 되쓰기의 owner·instigator·부모·socket·자리·상대 값, 새 revision에 없는 component의 자식은 새 root로, FinishSpawning 뒤 월드 위치, Settle이 hook을 다시 부르지 않음), `ParentRegeneratedTogether`(부모·자식 함께 — 부모 기록의 자식 항목 건너뜀, 새 부모 root에 붙음, owner 새 부모, 꺼짐 유지·Disable 없음), `ChecksLeaveWorldUnchanged`(Level handle StaleHandle·파괴 대기 Destroyed·Constructed InvalidArgument·record 비움, 목록 검사 실패 불변, 끝내지 않은 Entity AlreadyExists, Constructed 아닌 되쓰기·remap 없음 InvalidArgument, 정리 hook 안 Busy·대상 불변).
- **결과:** EngineTests `ActorRegeneration` 3·`StructuralHold` 8·`WorldSpawn` 17·`Destroy` 135·`Attach` 87·`World` 491 통과, 형식 깨끗. 다음: EI6c4(재생성 관찰자·묶음 조율·되돌리기).

### 32.40 EI6c4 상세 — R3 재생성 조율(개정 274)

2026-12-15 코드 확인:

- VM instance는 엔진 객체 생성 때 외부 instance 연산 `attach`(캡처한 초기값으로 `AttachInstance`)로 붙고 GC 회수 직전 `release`(`ForgetInstance` → `VmSession::Detach`)로 떨어진다 — World 정리(`DestroyActorNow`) 뒤에도 회수 전까지 붙어 있다. `Detach`는 유지 자원 필드를 멈추고 저장소를 버린다.
- VM 계획(`PlanModule`)은 붙은 instance(`HasInstancesOf` — 기반 사슬 포함)가 있는 클래스의 삭제·기반 변경을 거부한다. 필드 대응은 같은 이름 클래스 안의 이름 → `@formerly`이고, 표기·bank·slot이 같으면 옮김, 형태만 다르면 변환(`VmReloadConverter`), 아니면 손실이다. VM 밖에서 instance 값을 꺼내고 넣는 API는 없다.
- `ReloadClasses`는 판정(기반·소유 component 변경 + instance → Unsupported) → VM 계획 → 자리 확보 → TypeRegistry 등록(+ 엔진 배치 검사 — instance가 있으면 Unsupported, `undoTypes`로 되돌린다) → VM 적용 → 기록 교체 순이다. 참조 교체(`ReplaceReferences`)는 편집 데이터 빌드 전용이다(c2-D1). World 도우미는 c3(32.38절)이다.

결정(c-D1·c-D3·c-D4 상세):

- **c4-D1 재생성 대상:** instance가 있는 R3 클래스(기반 변경, 엔진 배치 변경)의 instance(그 Sparks 파생 포함 — 기반이 준비에 있으면 파생도 준비된다)다. 받을 조건은 재생성 처리기가 있고(`SetRegenerationHandler` — c4-D4), 편집 데이터 빌드이고, 공유 요청이 아니다(c4c). 하나라도 아니면 지금처럼 Unsupported이고 문구에 빠진 조건을 붙인다. 소유 component 구성 변경은 c5, Sparks component 클래스 instance는 처리기가 Unsupported로 거부한다(c5).
- **c4-D2 VM 값 보관(c4a — `VmSavedValues`):** `SaveInstanceValues(instance, out)`는 instance 클래스 사슬(파생 → 기반)의 쓰기 bit가 있는 필드마다 (클래스 이름, 필드 이름, 옛 링크 모듈, 필드 번호, bank·slot, 값 — Buf는 참조를 쥔다)를 담는다. 유지 자원 필드(`BytecodeFieldHeld`)는 옛 instance 끝에서 멈추므로 담지 않고 `held`로 센다. `RestoreInstanceValues(instance, saved, report)`는 새 사슬 필드마다 같은 이름 클래스의 같은 이름 필드를 먼저, 없으면 사슬 어디서든 같은 이름(기반 변경으로 필드가 다른 클래스로 옮긴 경우 — UE `CopyPropertiesForUnrelatedObjects`의 이름 대응), 그다음 `@formerly`로 원천을 찾고, R2와 같은 규칙(표기·bank·slot 같음 → 옮김, 형태만 다름 → 변환, 그 밖 → 손실)으로 쓰고 쓰기 bit를 세운다. 쓴 칸은 Changed를 발행하지 않는다(reload 보존 규칙). 보고는 moved·converted·lost·held다. `ReleaseSavedValues`가 쥔 Buf를 놓는다. 실패: 실행 중·reload 적용 중 WrongContext·Busy, 붙지 않은 instance InvalidArgument, 할당 OutOfMemory(보관은 out을 비운다, 복원은 쓴 칸이 남는다 — 호출자가 instance를 버린다).
- **c4-D3 VM 계획의 떠날 instance(c4a):** `PlanReload(..., leaving)` — host가 적용 전에 뗄 VM instance 번호다. 계획의 삭제·기반 변경 판정과 instance 수는 그들을 보지 않는다. 적용(`ApplyReload`)은 떠날 instance가 아직 붙어 있으면 InvalidArgument다(계약 — 계획을 다시 세운다).
- **c4-D4 처리기(`ScriptRegenerationHandler` — ScriptRuntime 공개, 추상 클래스):** `Capture(objects)`(읽기 — World 기록), `End(objects)`(즉시 종료 — 옛 revision 스크립트 Disable·Destroy가 돈다), `Spawn(objects, fresh)`(기록마다 지연 생성 — 타입은 기록의 TypeId, 그때 현재 revision), `Restore(objects, fresh)`(owner·instigator·켜짐·부착 — 묶음 옛 → 새), `Finish(fresh)`(FinishSpawning — 하나씩), `Discard(fresh)`(만든 새 객체를 끝낸다 — 실패 정리), `Reset()`(기록을 버린다). ScriptWorld가 World마다 둔다(`ScriptSession`·`ScriptWorldSubsystem` — revision 관찰자와 같은 자리) — c3 World 도우미를 부른다. Actor가 아닌 객체는 `Capture`가 Unsupported다.
- **c4-D5 순서(`ReloadClasses` — c-D1·c-D3):**
  1. 판정: R3 + instance 클래스를 재생성 집합에 넣는다(c4-D1 조건이면). 재생성 객체는 그 클래스 instance 객체 전부다(runtime의 `instances_`).
  2. TypeRegistry 등록과 엔진 배치 검사를 VM 계획 앞으로 옮긴다(되돌릴 수 있다 — 실패하면 `undoTypes`). 배치가 바뀐 클래스의 instance도 재생성 집합이다(조건이 아니면 지금처럼 Unsupported).
  3. VM 계획(떠날 instance = 재생성 객체의 VM 번호) → 자리 확보·이벤트 블록(재생성 객체는 빼고).
  4. 재생성 시작(되돌릴 수 없는 첫 단계): `Capture` → 객체마다 `SaveInstanceValues` → `End` → 아직 붙은 instance는 `ForgetInstance`(회수 전 VM에서 뗀다 — GC `release`는 할 일이 없다). 종료 hook이 새 instance를 만들었으면 계획을 다시 세운다(떠날 것 없이).
  5. VM 적용 → 기록 교체(지금과 같다).
  6. 재생성 끝: `Spawn` → 새 객체마다 `RestoreInstanceValues` → `Restore` → 참조 교체(`ReplaceReferences` 옛 → 새 Actor, 걸러 낼 필드 없음; VM `RemapObjects` 같은 표; 클래스 기록의 캡처 초기값 `RemapInitialRefValues`) → 객체마다 `Finish`(Awake·Enable — Start는 다음 시작 단계. 이미 Start한 instance도 새 생명이라 Start를 다시 받는다, SL 8.4). `Reset`.
  옮김 표는 Actor만이다(component 대응은 c5 — 옛 component를 가리키던 참조는 남는다, 옛 component는 끝났으므로 stale).
- **c4-D6 되살리기(c-D3):** 4 뒤 5가 실패하면(VM 계획 재수립·적용 실패, 공유 진행 문) TypeRegistry를 되돌리고(`undoTypes`) 같은 6 경로를 옛 revision(지금 현재)으로 밟는다. 6의 객체 하나가 실패하면(Spawn·값·부착·Finish) 그 객체만 잃는다: 만든 새 객체는 `Discard`하고 클래스·Entity와 원인을 Error 로그로 남긴다(`report.regenerationLost`). 참조 교체 실패는 이미 만든 객체를 둔 채 Error 로그다(옛 객체 참조가 남는다 — stale handle). reload 결과는 5의 성공 여부다(6의 손실은 보고로만).
- **c4-D7 보고:** `ScriptReloadReport`에 `regenerated`(새 객체 수)·`regenerationLost`·`regenerationValues`(VM 값 보고 — moved·converted·lost·held)를 더한다. 로그 한 줄에 함께 낸다.
- **나눔:** EI6c4a — VM(`VmSavedValues`·보관·복원·놓기, 계획 `leaving`). EI6c4b — ScriptRuntime 처리기·판정·순서·되살리기, ScriptWorld 처리기, 끝까지 시험(기반 변경 reload 뒤 새 객체·쓴 값 보존·부착·참조·Start 다시, 처리기 없으면 Unsupported, 적용 실패 되살리기, Awake fault 격리). EI6c4c — 공유 요청의 재생성(runtime 사슬 — 각 runtime 처리기, 사슬 되돌리기).
- **시험(c4a):** 보관·복원 — 같은 클래스 다른 기반(이름 대응), 기반으로 옮긴 필드, `@formerly`, 변환(enum case), 손실(표기 변경), 유지 자원 held, Buf 참조 수(놓기 뒤 누수 없음), 쓰지 않은 필드는 기본값, Changed 없음, 오류(붙지 않음·실행 중). 계획 — 떠날 instance가 있는 기반 변경 계획 성공, 떼지 않고 적용하면 InvalidArgument·session 불변, 떼고 적용하면 성공.

### 32.41 EI6c4a 구현 — VM 값 보관·복원, 계획의 떠날 instance(개정 275)

2026-12-15 구현. c4-D2·c4-D3대로이고, 구현하며 정한 것은 아래다(권장안으로 확정).

- **API(`SparksVm/VmSession.h`):** `VmSavedField{module, classIndex, field, first}`·`VmSavedValues{fields, values, held}`(이동만)·`VmRestoreReport{moved, converted, lost, held, unmatched}`, `SaveInstanceValues`·`RestoreInstanceValues`·`ReleaseSavedValues`(`Private/VmSessionRegenerate.cpp`). 둘 다 reload 적용 중(진행 문 안)은 Busy다(`RemapObjects`와 같다). `unmatched`는 어느 새 필드의 원천도 아닌 보관 필드(삭제)다.
- **쓰기 판정:** 필드의 slot 중 하나라도 쓰기 bit가 있으면 쓴 필드다. 복원은 쓴 필드의 모든 slot에 쓰기 bit를 세운다(다음 reload가 옮긴다).
- **계획:** `PlanReload(..., removing, leaving)` — 떠날 instance가 붙어 있지 않으면 판정 실패(InvalidArgument, 이유 "a leaving instance is not attached"). 계획은 (번호, 생성 번호)를 쥐고 `ApplyReload`는 같은 생성 번호로 아직 붙어 있으면 InvalidArgument(session 불변)다. 뗀 번호를 새 instance가 다시 쓰면 생성 번호가 달라 막지 않는다(그 새 instance는 계획 뒤 생성이라 낡은 계획 판정이 거부한다).
- **golden 지시(`RunGolden.cpp`):** `save #n`(`ok (fields N, held N)`), `restore #n`(`ok (moved …, unmatched N)` — 담은 값을 놓는다), `reload <버전> [keep|cancel] leaving|stay #n …`(leaving은 계획 뒤 적용 전에 떼고 뗀 session을 대조 기준으로 삼는다, stay는 떼지 않는다). 담은 값은 어느 출구에서도 누수 검사 전에 놓는다.
- **시험(`Conformance/Run/Regenerate`):** v1 `Mover : Base`(Shared는 Base)를 v2 `Mover : Motor`(Speed는 Motor로, Shared는 Mover로, enum 순서 변경, Count 형식 변경, `@formerly("Moniker") Title`, Gone 삭제, Fresh 추가)로 — 떠날 것 없는 계획 거부, `stay` 적용 거부·불변, `leaving` 적용, 새 instance에 복원(옮김 5·변환 1·손실 1·held 1·짝 없음 1, 유지 자원 Hum은 옛 instance 떼기에서 놓이고 새 instance는 null, 쓰지 않은 Untouched·새 Fresh는 기본값, Changed 없음). G4·G5 주입 실행의 누수 검사도 지난다.
- **결과:** EngineTests `SparksConformance` 23·`Sparks` 422·`Script` 357 통과, 형식 깨끗. 다음: EI6c4b(ScriptRuntime 처리기·순서·되살리기, ScriptWorld 처리기).

### 32.42 EI6c4b 상세 — 조율 정정(개정 276)

2026-12-15 코드 확인: reload는 World Tick 안의 스크립트 프레임 끝 엔진 단계(`EngineStage::ScriptFrameEnd` → `ScriptWorldSubsystem::RunFrameEnd` → `ApplyPendingReload` — 그 프레임의 파괴 정리 뒤, `RunEngineStage`는 `HookScope`를 열지 않아 Tick의 `hookDepth_` 그대로 — EI6c4d 정정)나 `BindWorld`에서 적용되므로 c3 `EndActorsForRegeneration`이 Busy다. `ReloadModulesIn`은 `ReloadClasses`가 돌아온 뒤에야 모듈 표와 R1 클래스 기록의 `module`을 새 revision으로 옮긴다(그 전에 스크립트가 R1 클래스 객체를 만들면 옛 링크로 붙는다). 옛 링크는 `retired_`로 가서 `SettleReload`까지 산다. `ForgetInstance`를 두 번 불러도 둘째는 할 일이 없다(`Detach`는 붙지 않은 번호에 Success). 32.40절을 아래로 정정한다(권장안으로 확정).

- **c4b-D1 프레임 끝 안전 지점(c3-D3 정정):** World가 스크립트 프레임 끝 엔진 단계를 도는 동안 그 단계의 hook 깊이를 둔다(`frameEndHookDepth_`). `EndActorsForRegeneration`은 Tick·hook 안이어도 그 깊이와 같으면(단계 자신 — 안의 hook은 더 깊다) 받는다. 그 밖의 Tick·hook 안은 지금처럼 Busy다.
- **c4b-D2 순서(c4-D5 2 정정 — 등록을 옮기지 않는다):** 등록을 VM 계획 앞으로 옮기면 모든 R2 reload의 되돌리기가 바뀐다. 대신 재생성 집합을 판정에서 정한다: 기반이 바뀌고 instance가 있는 클래스를 표시하고, **기록 사슬에 표시한 클래스가 있는 instance 전부**(VM `HasInstancesOf`가 세는 것과 같다 — 파생 포함)가 재생성 집합이고 첫 VM 계획의 떠날 instance다. 등록 때 엔진 배치가 바뀐 클래스의 instance(집합 밖이면)를 더한다(VM은 그들을 거부하지 않는다). 첫 계획은 검사다: 재생성 시작(Capture → 값 보관 → End → ForgetInstance) 뒤 **언제나** 떠날 것 없이 계획을 다시 세워 그 계획을 적용한다. 종료 hook이 바뀐 클래스의 객체를 새로 만들면(이벤트 블록·쓰기 대기열 자리를 잡지 않은 instance) 실패로 보고 되살린다(c4-D6).
- **c4b-D3 재생성 끝의 자리(c4-D5 6 정정):** `Spawn` 이후(새 객체 생성 — Awake·Enable 스크립트가 돈다)는 `ReloadModulesIn`의 모듈 확정·캡처 대상 이동 뒤, `SettleReload` 앞에서 한다(보관 값의 옛 링크가 `retired_`로 산다). 되살리기(c4-D6)는 `fail` 정리(더한 모듈·묶음 되돌리기) 뒤 같은 경로를 옛 revision으로 밟는다. 재생성 작업은 `ReloadModulesIn`이 쥐고 `ReloadClasses`에 넘긴다(공유 요청 — `step`이 있으면 넘기지 않는다, c4c).
- **c4b-D4 처리기 모양(c4-D4 정정):** `ScriptRegenerationHandler`(`ScriptRuntime/ScriptRegeneration.h`) — `Capture(objects)`·`End(objects)`는 묶음, `Spawn(old) → fresh`·`Restore(old, fresh, pairs)`·`Finish(fresh)`·`Discard(fresh)`는 객체 하나씩(객체마다 잃을 수 있다), `Reset()`. `pairs`는 지금까지 만든 (옛, 새) 쌍 전부다(`ScriptRegenerationPair`). `Capture` 실패는 아무것도 바꾸지 않은 거부다(Actor가 아닌 객체는 Unsupported, 그 밖은 처리기 오류 그대로 — 문구에 원인, EI6c4d 정정). `ScriptRuntime::SetRegenerationHandler(handler)`(null이면 뗀다).
- **c4b-D5 ScriptWorld 처리기:** `ScriptSession`이 `ScriptWorldRegeneration`(비공개)을 쥐고 `SetWorldCallbacks(world)`에서 그 World로 둔다(null이면 뗀다 — `ScriptWorldSubsystem`은 바꾸지 않는다). `Capture`는 c3 기록을 객체마다 만들고 이 World의 Actor가 아니면(StaleHandle — component 등) Unsupported, `End`는 `EndActorsForRegeneration`, `Spawn`은 기록의 TypeId로 `SpawnActorForRegeneration`, `Restore`는 묶음 쌍과 옛 root → 새 root를 옮김 표로 `RestoreActorRegeneration`, `Finish`는 `FinishSpawning`, `Discard`는 Constructed 새 Actor를 `EndActorsForRegeneration`으로 끝낸다(실패는 Error 로그).
- **c4b-D6 참조 교체 표:** VM `RemapObjects`의 from은 옛 객체의 instance 열쇠(`instances_` key — 끝난 객체의 `ToVm`에 기대지 않는다), to는 새 객체의 `ToVm`이다. `ReplaceReferences`·`RemapObjects`·`RemapInitialRefValues` 실패는 Error 로그다(만든 객체는 둔다 — c4-D6).
- **c4b-D7 받을 조건과 문구(c4-D1):** 편집 데이터 빌드(`ROCKS_WITH_EDITOR_DATA`), 처리기, 공유 요청 아님. 아니면 지금 문구("… needs an R3 reload (EI6c) while it has N live objects") 뒤에 빠진 조건을 붙인 Unsupported다("; regenerating them needs a regeneration handler (bind the script session to a World)" · "… an editor data build" · "… is not supported in a shared type-registry reload yet (EI6c4c)"). 소유 component는 지금처럼 거부다(c5).
- **c4b-D8 보고:** `ScriptReloadReport`에 `regenerated`(Finish까지 간 새 객체 수)·`regenerationLost`·`regenerationValues`(`sparks::VmRestoreReport` 합)다. 적용 로그 한 줄에 셋을 더한다. 되살리기는 결과가 실패라 보고가 없고, 되살린 수와 잃은 수를 Warning 로그로 남긴다.
- **시험(`ScriptWorld/Tests/ScriptWorldRegenerationTests.cpp`):** 프레임 끝 reload의 기반 변경(새 Actor·같은 Entity·쓴 값·`Start` 다시·새 기반 필드 기본값·옛 handle 끝남·다른 Actor의 Sparks 참조와 엔진 owner 참조가 새 Actor로·부모 부착 유지·보고), 파생까지 재생성, 처리기 없는 session(묶기 전 요청이 아닌 직접 runtime — 기존 `ScriptReload_*`) 문구, Capture 거부 불변(component 객체는 c5), World 시험 `ActorRegeneration_EndsAtScriptFrameEnd`. 기존 `ScriptWorld_ReloadRefusalKeepsRevision`은 거부 예로 instance가 있는 클래스 삭제를 쓴다.

### 32.43 EI6c4b 구현 — 조율·ScriptWorld 처리기(개정 277)

- **c4b-D9 두 번 등록(구현에서 정함 — 32.44절 c4c-D1이 대신한다):** 배치 비교는 새 revision 레코드가 있어야 하므로 먼저 등록해 재생성 집합을 정한다. 그 뒤 종료 hook이 새 revision을 보면(예: `on Disable`에서 바뀐 클래스 Actor를 만들면 그 객체가 새 revision lease를 쥔다) 거부 때 `RevertRevision`이 Busy가 되어 되돌릴 수 없다. 그래서 집합이 있으면 새 등록을 모두 걷고(`undoTypes`) 시작(Capture·값 보관·End·Forget)한 뒤 다시 등록한다. 종료한 instance는 이미 없으므로 두 번째 등록은 집합을 늘리지 않는다. hook이 바뀐 클래스 객체를 만들면 옛 revision 객체라 등록 전 거부(Busy)가 그대로 되돌린다.
- **c4b-D2 정정:** 시작 뒤 실패(다시 등록·다시 계획·VM 적용)는 모두 `refuse`로 돌아가고, 호출자(`ReloadModulesIn`의 `fail`)가 `ended`면 `FinishRegeneration(work, nullptr)`로 옛 revision 객체를 되살린다.
- **hook 규칙:** `on Destroy()`는 spawn을 금지하므로(Sparks 규칙) 종료 중 spawn 시험은 `on Disable()`을 쓴다.
- **남은 것(EI6c5):** Actor의 `owner_`·`instigator_`는 `ROCKS_NATIVE()` handle이라 `ReplaceReferences`가 옮기지 않는다 — 재생성된 Actor를 owner로 가리키는 다른 Actor는 옛 handle을 쥔다. 재생성 Actor 자신의 owner는 Capture 기록이 옮긴다. Sparks component 객체 재생성도 c5다.
- **컴파일러 정정(S0321):** schema가 문맥 이름의 타입(예: `World`)을 선언하지 않으면 그 이름이 진단 없이 Error 종류가 되어 IR 불변 검사 Fatal로 이어졌다. `CheckIdentifier`가 S0321 `ContextNameUnavailable`을 내고, IR 불변 위반 Fatal은 명령 번호·op·byte offset을 로그에 남긴다(`IrBuilder::Validate(uint32& failed)`). 시험 `SparksNames_ContextWithoutSchemaType`.
- **시험 실제:** `ScriptWorld_RegenerationRebasesActors`(기반 변경 — 파생 포함 셋 재생성, 값 7개 이동, 새 기반 필드 기본값, owner 유지, 다른 Actor의 Sparks 참조 이동, 다음 tick `Start` 다시), `ScriptWorld_RegenerationRollsBackWhenEndSpawns`(종료 hook spawn → Busy, 옛 revision으로 되살림·Warning 로그·다음 tick 동작), World `ActorRegeneration_EndsAtScriptFrameEnd`, 처리기 없는 직접 runtime 문구는 `ScriptReload_*`, `ScriptWorld_ReloadRefusalKeepsRevision`은 instance가 있는 클래스 삭제 거부. Capture 거부(Actor 아닌 객체) 시험은 component 재생성과 함께 c5로 미룬다.
- 이 문서는 500줄을 넘었다(장별 폴더 분리는 EI6c 끝에 이동 커밋으로 한다).

### 32.44 EI6c4c 상세 — 공유 요청의 재생성, 종료 중 생성 막기(개정 278)

2026-12-15 코드 확인: 공유 요청(`ScriptTypeShare::ReloadModules`)은 runtime 사슬이다. runtime i의 `ReloadClasses`가 VM 적용 진행 문 안에서 runtime i+1의 `ReloadModulesIn`을 부르므로, 안쪽 runtime의 판정·재생성 시작은 바깥 runtime(모듈 lead)이 새 revision을 등록한 뒤에 돈다. 안쪽이 먼저 확정하고 바깥이 이어 확정하며, 사슬이 끝난 뒤 `ScriptTypeShare`가 runtime마다 `SettleReload`를 부른다. 객체 생성의 외부 instance `Attach`는 객체 Registry를 묶은 runtime의 기록(`ClassForHandle`)으로 간다 — 확정 전이면 옛 기록이다. Attach 실패는 객체 생성 실패다(Registry가 거둔다).

결정:

- **c4c-D1 종료 중 생성 막기(c4b-D9를 대신한다):** 재생성 시작의 `End` 동안 runtime은 이번 reload에서 바뀌는 클래스 기록(준비의 옛 기록 — 재생성·제자리 R2 모두 — 과 지울 클래스 기록) 목록을 건다. 그 동안 `Attach`가 목록의 기록으로 새 객체를 붙이려 하면 Busy이고 Warning 로그를 남긴다("Sparks object of class {Class} cannot be made while objects of changed Sparks classes are ended for a reload"). 종료 hook(`on Disable` 등)의 생성은 실패 결과를 받고 reload는 이어진다. 까닭: 사슬의 안쪽 runtime은 바깥이 등록한 새 revision 아래에서 `End`가 돌므로 c4b-D9(등록을 걷고 시작한 뒤 다시 등록)로는 hook이 새 revision 객체를 만드는 것을 막을 수 없다 — 그 객체가 새 revision lease를 쥐면 거부 때 `RevertRevision`이 Busy라 되돌릴 수 없다. 생성 거부는 단일·사슬 공통 규칙이고 등록은 한 번이다. 생존 instance 수 검사는 계약 검사로 남긴다(Busy).
- **c4c-D2 사슬의 재생성 작업:** `ScriptReloadChain.regenerations[i]`가 runtime i의 작업을 쥔다(`ScriptTypeShare`가 runtime마다 만든다). 받을 조건은 runtime마다(처리기·편집 데이터 빌드)이고 공유 요청 조건은 없앤다.
- **c4c-D3 사슬 끝·되살리기:** 사슬이 성공하면(모든 runtime 확정) `ScriptTypeShare`가 runtime 순서로 `FinishRegeneration(work, &reports[i])`를 부른 뒤 `SettleReload`를 부른다. 사슬이 실패하면(모든 runtime이 되돌렸고 lead의 TypeRegistry도 옛 revision이다) 끝낸 작업마다 `FinishRegeneration(work, nullptr)`(옛 revision으로 되살림 — Warning), 끝내지 않은 작업은 `DropRegeneration`이다. `ReloadModulesIn`의 거부 정리는 사슬 요청이면 작업을 건드리지 않는다(안쪽 runtime이 혼자 되살리면 새 revision이 아직 현재라 그 객체가 lead의 되돌리기를 막는다).
- **c4c-D4 보고:** `ReloadAddReport`가 `regenerated`·`regenerationLost`·`regenerationValues`를 더하고 공유 적용 로그 한 줄에 낸다.
- **시험:** 단일 — 종료 hook의 생성 거부(reload 성공, hook 결과 없음, Warning). 공유(`ScriptWorld/Tests/ScriptWorldShareRegenerationTests.cpp`) — 두 World의 기반 변경 재생성(두 World 모두 새 Actor·값·보고 합), 바깥 runtime이 끝낸 뒤 안쪽 runtime 거부(instance 있는 클래스 삭제) → 바깥 World Actor가 옛 revision으로 되살아남(Warning), 두 World 모두 다음 tick 동작.

### 32.45 EI6c4c 구현 — 사슬 재생성, 떠난 runtime의 옛 기록, 고아 해제 순서(개정 279)

- 32.44절 c4c-D1–D4대로 구현했다. 등록은 한 번이고(c4b-D9 걷음), 종료 동안 `ScriptRuntime::ending_`(작업의 `frozen` — 준비의 옛 기록·지울 기록)이 걸려 `Attach`가 Busy·Warning이다. 값 보관은 종료 앞이므로 종료 hook이 쓴 값은 새 객체로 가지 않는다.
- **c4c-D5 떠난 runtime의 옛 revision 기록(구현에서 정함):** 재생성으로 끝낸 객체는 GC 회수까지 옛 revision이고 그 함수표 문맥·필드 연산표는 그 revision을 등록한 runtime의 옛 클래스 기록이다. 그 runtime이 먼저 떠나면(다른 World의 끝낸 객체가 남았다) 기록이 해제되어 회수 때 해제된 기록을 읽었다. `~ScriptRuntime`은 공유 객체가 남의 것이면 `CollectRetired` 뒤 아직 회수되지 않은 revision의 옛 기록(클래스·enum·struct, 해제 대기 아님)을 `ScriptTypeShare::KeepRetired`로 넘기고, 공유 객체는 `ReleaseKept`(runtime의 `ReleaseRetiredClasses`가 부른다)로 회수된 것을 놓는다. 넘기기 할당 실패는 Fatal이다(원인 로그). `UnregisterClasses`는 먼저 회수된 옛 기록을 놓는다(그것이 쥔 lease가 해제를 막는다).
- **c4c-D6 고아 등록 해제 순서(기존 버그 정정):** 등록 runtime이 먼저 떠나며 넘긴 기록은 클래스 목록의 끝부터 쌓이므로(파생·의존자가 앞) `UnregisterOrphans`는 앞에서부터 푼다. 뒤에서 풀면 기반이 파생보다 먼저라 Busy였다(한 모듈에 기반·파생이 있고 등록 runtime이 먼저 떠난 경우 — 기존 시험은 클래스 하나였다).
- 시험: `ScriptWorld_RegenerationRefusesSpawnWhileEnding`(옛 `RollsBackWhenEndSpawns`를 바꿈), `ScriptWorld_ShareRegenerationRebasesBothWorlds`(두 World 재생성·보고 합·lead 먼저 떠남·등록 모두 풀림), `ScriptWorld_ShareRegenerationRollsBackWhenInnerRefuses`. 공유 시험은 session을 거치지 않고 `ScriptTypeShare::ReloadModules`를 직접 부른다(session의 공유 요청 경로는 아직 없다 — runtime 단독 `ReloadModules`를 부른다).
- 리뷰(EI6c4a·c4b, 2026-12-15) 지적은 EI6c4d(리뷰 반영)로 다룬다: 사라진 instance의 null 블록 해제, 종료 hook이 만든 지연 이벤트 블록, `$init`이 복원 값을 덮음, 값 타입 revision, 재생성 집합 검사 비용, 버린 새 Actor를 가리키는 부착, 로그·Capture 오류·문서 정정, 빠진 시험.

### 32.46 EI6c4d — EI6c4a·c4b 리뷰 반영(개정 280)

리뷰(2026-12-15, 리뷰어 하나 — 647b0b0d2·2488af997·3ec57048e) 반영이다. 결정은 권장안으로 확정했다.

- **c4d-D1 사라진 instance의 이벤트 블록(must):** 재생성 시작 뒤 사라진 instance 몫의 새 블록은 놓고 null로 둔다. 거부 정리(`refuse`)는 null을 건너뛴다(전에는 null을 해제해 크래시 — 엔진 배치 변경 instance에 블록이 있고 시작 뒤 실패할 때).
- **c4d-D2 종료 hook이 만든 이벤트 블록(must):** 재생성 시작 뒤 남는 instance 중 바뀌는 클래스(준비의 옛 기록)이고 블록이 있는데 새 블록이 없는 것(종료 hook이 처음 구독·바인딩해 옛 기록으로 지연 생성)도 새 revision 블록을 만든다(옮길 블록 열쇠는 HashSet). 실패는 등록을 걷고 거부한다.
- **c4d-D3 `$init`과 값 복원(must):** 재생성 끝은 캡처하지 않은 클래스(NeedsInit·reload 뒤 캡처 실패)면 `RunInit`을 먼저 돌리고(새 필드 초기값) 그 위에 값을 되쓴다. instance에 `initialized`를 두어 Awake의 `Initialize`가 다시 돌리지 않는다(전에는 Awake의 `$init`이 되쓴 값을 덮었다). `RunInit` 실패는 그 객체를 잃는다. 시험은 없다: 소스 Sparks의 필드 초기값은 상수만 허용해 NeedsInit은 bytecode 패치·instance 메모리 예산으로만 생긴다(World 시험에서 만들 수 없다 — 후속 c5 시험 묶음에서 VM 예산 주입을 검토).
- **c4d-D4 재생성 집합 검사 비용(should):** 집합 표지는 `InstanceState.regenerating`(거부 정리가 지운다)이고 VM `PlanReload`의 떠날 instance 판정은 bit 표다(`HasInstancesOf`가 instance마다 leaving 전체를 돌던 것을 없앴다).
- **c4d-D5 버린 새 객체를 가리키는 부착(should):** `Restore`의 `pairs`는 그때까지 만든 쌍이라 뒤 객체가 `Restore`·`Finish`에서 실패해 버려지면 앞 객체의 부착·owner가 버린 새 Actor를 가리킬 수 있다. 정한다: 잃은 객체를 가리키던 엔진 상태는 끝난 Actor(stale)를 가리킨다 — 옛 Actor를 가리키는 것과 결과가 같다(둘 다 끝났다). 잃은 객체는 Error 로그로 알린다.
- **c4d-D6 값 타입 revision(should, 조건부):** 값 타입(enum·struct) 새 revision은 클래스 판정 전에 등록되므로 종료 hook이 Sparks struct 값을 엔진 쪽에 만들면 새 revision lease를 쥘 수 있다. 그러면 그 뒤 거부의 `RevertRevision`이 Busy로 Fatal이다(원인 로그). 경로가 실제로 lease를 잡는지 확인하지 못했다 — EI6c5에서 값 타입 lease를 잡는 엔진 경로를 조사해 막거나(종료 동안 값 타입 생성 거부) 순서를 바꾼다.
- **c4d-D7 로그·처리기 오류:** 잃은 객체 로그에 옛 객체 번호를 넣는다(Entity는 World 처리기가 안다 — c4-D6 문구 정정). `Capture`의 StaleHandle 밖 오류는 그대로 돌려준다(c4b-D4 문구 정정).
- **c4d-D8 값 보고 로그:** 재생성이 있으면 적용 로그 뒤 한 줄로 값 보고(moved·converted·lost·held)를 낸다(인자 수 상한 때문에 적용 로그와 나눈다).
- 문서 정정: 32.42절의 `hookDepth_` 1(실제는 Tick의 깊이), c4b-D4 `Capture` 오류.
- 남은 빠진 시험(후속 — c5 시험 묶음): 엔진 배치 변경 재생성(성공·블록 있는 되살리기 — Sparks 클래스는 엔진 배치를 바꿀 소스 수단이 interface 구현 표뿐이라 c5의 component 구성 변경과 함께), VM 적용·재계획 실패 되살리기(공유 사슬 거부로 같은 경로를 시험한다 — 32.45절), Awake fault 격리, Spawn·Restore·Finish 실패의 Discard·`regenerationLost`, 부모 부착 유지, 종료 hook의 이벤트 구독, 편집 데이터 빌드 아님 문구, c4a golden의 오류 경우(붙지 않은 instance, 실행 중 save·restore).

### 32.47 EI6c5 상세 — 소유 component와 Actor graph 재생성(개정 281)

2026-12-15 코드·UE 확인:

- 판정(`ScriptReloadClasses.cpp` judge)은 instance가 있는 클래스가 소유 component를 가지면(옛·새 어느 쪽이든) 무엇이 바뀌었든 Unsupported다. 소유 component 구성(SubobjectGuid·타입·부착·flags)은 엔진 subobject 표라서 `TypeLease::HasSameObjectLayout`(수·`SameSubobject`)이 배치 변경으로 본다 — 등록 뒤 배치 검사가 이미 재생성 집합으로 보낼 수 있다.
- 재생성 처리기(`ScriptWorldRegeneration::Capture`)는 World Actor만 받는다. Sparks component instance가 집합에 들면(그 클래스의 기반 변경) Unsupported다.
- 선언 subobject는 Outer = 소유 객체, 출처 `ObjectOrigin::ClassSubobject`이고, 새 Actor 생성(`ConstructionContext::CreateDeclaredSubobjects`)이 새 revision 표대로 새로 만든다. 살아 있는 객체의 선언 subobject를 SubobjectGuid로 읽는 공개 API는 없다(`ConstructionContext::DeclaredSubobject`는 공개 전 객체만, `ObjectRegistry::ClearSubobjectField`는 쓰기).
- Sparks component 클래스는 자기 소유 component를 선언할 수 없다("must not declare owned components of its own"). 엔진 component는 C++ 선언 subobject를 가질 수 있다.
- UE 5.8: `ReplaceActorHelper`(`KismetReinstanceUtilities.cpp` 2600행대)는 옛 Actor의 생성 component를 버리고(`DestroyConstructedComponents`) `UEngine::CopyPropertiesForUnrelatedObjects`(`UnrealEngine.cpp` 18589행)로 옮긴다. 그 함수는 옛 객체 아래 subobject를 중첩까지 모아(`GetObjectsWithOuter` — `IncludeNestedObjects`) **옛 Outer 기준 경로 이름**(`GetPathName(OldObject)`)으로 새 subobject와 짝 짓고 값을 복사하며, 짝을 교체 표(`OptionalReplacementMappings`)에 넣어 참조를 새 subobject로 돌린다.

결정:

- **c5-D1 판정:** 소유 component 일괄 거부를 없앤다. 구성이 같으면 instance 제자리 R2다(생성 인자 변경은 새 객체부터 — SL 필드 초기값 규칙과 같다). 구성이 바뀌면 배치 변경이라 기존 배치 경로로 재생성 집합이다(받을 조건은 c4-D1과 같다).
- **c5-D2 Actor graph 단위:** 재생성 집합에 넣는 instance가 선언 subobject(출처 ClassSubobject)면 Outer 사슬을 출처가 ClassSubobject가 아닌 첫 객체(뿌리)까지 올라가 뿌리를 대신 넣는다. 뿌리 클래스가 바뀌지 않았어도 지금 revision으로 새로 만든다(UE도 Actor를 통째로 다시 만든다). 뿌리가 이 runtime의 Sparks instance가 아니면 Unsupported("… is owned by an object that is not a Sparks object of this runtime"). 실행 중 더한 component(출처가 ClassSubobject가 아님)는 c5c 전까지 처리기 `Capture`가 Unsupported이고 문구에 c5c를 적는다.
- **c5-D3 부분 목록:** 뿌리를 집합에 넣을 때 그 선언 subobject를 펼친 표 순서로 읽어 부분(part) 목록(부모 부분 번호 — 뿌리면 없음, SubobjectGuid, 타입, 옛 handle)을 만들고 엔진 component의 중첩 선언 subobject도 너비 우선으로 더한다. 이 runtime의 Sparks instance인 부분은 instance 표지(`regenerating`)를 켠다 — 시작 전 생존 수 비교·이벤트 블록 옮기기가 뿌리와 같이 본다. 목록은 집합에 넣을 때(시작 전) 만든다.
- **c5-D4 값과 짝:** 시작(`BeginRegeneration`)은 Sparks 부분의 VM 값을 뿌리와 함께 보관하고 종료 뒤 뗀다. 끝(`FinishRegeneration`)은 새 뿌리를 만든 뒤 새 선언 subobject를 같은 순서로 읽어 (짝 지은 부모, SubobjectGuid, 같은 타입)으로 새 부분과 짝 짓는다(UE는 경로 이름 — Rocks는 이름을 바꿔도 남는 SubobjectGuid). 같은 Guid라도 타입이 바뀌면 짝이 아니다(참조 칸의 기대 타입을 깨지 않게). 짝이 있고 둘 다 Sparks instance면 뿌리와 같은 규칙(캡처하지 않은 클래스는 `$init` 먼저, `initialized`, 값 되쓰기)이다. 짝이 없는 옛 부분(삭제·타입 변경)은 보관 값을 놓고 버린 부분으로 센다. 부분 값 되쓰기 실패는 그 부분 값만 잃는다(원인 로그 — 뿌리는 잃지 않는다).
- **c5-D5 참조:** 짝 지은 부분 (옛, 새)을 묶음 쌍에 더한다: 처리기 `Restore` 쌍(다른 Actor component가 붙어 있던 옛 component → 새 component), 엔진 `ReplaceReferences`, VM `RemapObjects`(Sparks 부분), 캡처 초기값. 짝 없는 옛 부분을 가리키던 참조는 끝난 객체를 가리킨다(stale — UE도 같다).
- **c5-D6 보고:** `ScriptReloadReport::regeneratedParts`(짝 지은 부분)·`regenerationDroppedParts`(버린 옛 부분)를 더하고 재생성 로그 줄에 붙인다.
- **c5-D7 Core 읽기:** `ObjectRegistry::ReadDeclaredSubobjects(access, owner, Span<DeclaredSubobjectValue> out) → Result<usize>` — 펼친 subobject 표 순서의 (SubobjectGuid, 소유 필드 값 — null이면 null)을 out에 쓰고 수를 돌려준다. 표가 없는 타입은 0이다. 오류: owner handle 규칙(Resolve), 타입 조회, out이 표보다 작음(InvalidArgument). 바꾸지 않는다.
- **c5-D8 나눔:**
  - EI6c5a — c5-D1–D7: Core 읽기, 판정, graph 단위, 부분 값·짝·참조, 보고.
  - EI6c5b — 엔진 반사 필드 복사(Actor와 짝 지은 component — UE `CopyPropertiesForUnrelatedObjects` 대응, 상세는 그 단계 스펙).
  - EI6c5c — 실행 중 더한 component(c-D5 — 새 Actor로 다시 만들기·값·부착·쌍).
  - EI6c5d — 다른 객체의 native handle(Actor `owner_`·`instigator_`, Component `owner_`) 옮기기.
  - EI6c5e — 값 타입 revision과 종료(c4d-D6), 남은 시험 묶음(32.46절).
- **시험(c5a):** Core — 표 순서·Guid·null 필드, 표 없는 타입 0, out 모자람, 끝난 owner. ScriptWorld(`ScriptWorldComponentRegenerationTests.cpp`) — 소유 component가 있는 Actor의 필드 추가는 제자리(재생성 0, 같은 handle), 소유 component 추가는 재생성(옛 component 짝·Sparks 값 이동·다른 Actor 참조가 새 component로·새 component 기본값·보고), 소유 component 삭제는 버린 부분 1, Sparks component 클래스 기반 변경은 소유 Actor 재생성(Actor 클래스 그대로·component 값 이동).

### 32.48 EI6c4e — EI6c4c·c4d 리뷰 반영(개정 282)

리뷰(2026-12-15, 리뷰어 하나 — 0af7ba5f3·8fb1cb052) 반영이다. must는 없었다. 결정은 권장안으로 확정했다.

- **c4e-D1 `$init` fault:** 재생성 끝의 `RunInit`이 fault로 끝나도(Result 성공·결과 Faulted) 그 객체를 잃는다(Discard·`regenerationLost` — 보통 생성의 `Initialize` fault가 생성 실패인 것과 같다). 잃은 객체 로그는 "… raised a script fault"다. c4d-D3 문구의 "실패"는 fault를 포함한다.
- **c4e-D2 넘긴 기록의 runtime:** `KeepRetired`가 넘기는 옛 기록은 떠난 runtime을 가리키지 않는다 — 클래스 기록의 `runtime`(null)·`captured`(거짓), 필드 기록·struct 상자 멤버의 `runtime`(null)·`keyPath`·`keyName`(빈 글자 — runtime key 저장소), 이벤트 기록의 key(빈 글자)다. 고아 넘기기(32.22절)와 같은 규칙이고, 그 기록을 쓰는 연산은 공유 번호로 살아 있는 runtime의 기록을 찾는다(c4c-D5 보충).
- **c4e-D3 `ReleaseKept` 되풀이:** 클래스 기록을 놓으면 그 필드의 struct lease가 풀려 struct revision이 회수될 수 있으므로 놓은 것이 없을 때까지 되풀이한다.
- **c4e-D4 종료 동안 새로 더한 클래스:** 이번 reload가 새로 더한 클래스(옛 기록이 없다)는 종료 앞에 등록되므로 그 새 기록도 `frozen`에 넣는다(엔진 관찰자가 TypeId로 만들면 lease가 거부 되돌리기의 등록 해제를 Busy로 막는다).
- 남은 빠진 시험(c5e 묶음에 더한다): `RunInit` fault(예산 주입), 넘긴 struct·enum 기록 회수(다른 World가 옛 struct revision 값을 쥔 채 lead가 먼저 떠남), c4c-D6 앞에서부터 해제의 struct·enum 단계(담는 struct와 멤버 struct가 한 모듈).

### 32.49 EI6c5a 구현 — 소유 component와 Actor graph 재생성(개정 283)

- **Core:** `ObjectRegistry::ReadDeclaredSubobjects`·`DeclaredSubobjectValue`(`ObjectRegistry.h`, `DeclaredSubobjects.cpp` — c5-D7). 시험 `ReferenceSlot_ReadDeclaredSubobjects`(표 순서·Guid·칸 필드, 비운 필드 null, 표 없는 타입 0, out 모자람, null owner).
- **판정(`ScriptReloadClasses.cpp`):** 소유 component 일괄 거부를 지웠다. 집합 추가(`regenerate`)는 `RegenerationRoot`(출처 ClassSubobject면 Outer 사슬)로 뿌리를 찾아 뿌리 item을 만들고 `ListRegenerationParts`로 부분 목록을 채운다. 뿌리가 이 runtime instance가 아니면 Unsupported("… owned by an object that is not a Sparks object of this runtime"), 선언 subobject인데 뿌리 부분 목록에 없으면(소유 필드를 비웠다) Unsupported다. 오류는 ErrorCode로 돌려 거부 정리(`DropRegeneration`)가 표지를 지운다.
- **작업(`ScriptRegenerationWork.h`):** `ScriptRegenerationPart`(부모 번호·Guid·타입·옛 객체·Sparks instance인지·VM 열쇠·보관 값·새 객체)와 `ScriptRegenerationItem::parts`.
- **재생성(`ScriptReloadRegenerate.cpp`):** 시작은 Sparks 부분 값을 보관하고 종료 뒤 뗀다. 끝은 뿌리 값 복원 뒤 `CarryRegenerationParts`가 새 뿌리(와 짝 지은 부모)의 선언 subobject를 읽어 (Guid, 같은 타입)으로 짝 짓고 Sparks 부분은 `$init`(캡처하지 않은 클래스 — fault 포함)·`initialized`·값 복원을 한다. 부분 실패는 Error 로그("The script values of declared component #… were lost")로 그 값만 잃는다. 뿌리를 잃으면 부분 보관도 놓는다.
- **c5a-D1 VM 기본값 합성의 component 생성(구현에서 정함):** 제자리 R2의 새 필드 기본값은 새 `$init`을 클래스 임시 저장소로 돌려 만든다(SparksVm 5절). 소유 component가 있는 클래스의 `$init`은 component를 만들므로(NEWC — 캡처 밖이면 계약 위반 fault) 적용이 InvalidArgument로 실패했다. 기본값 합성도 초기값 캡처처럼 초안으로 받고(임시 캡처 기록 — 끝나면 놓는다) 그 Ref 자리는 null로 둔다. 소유 필드는 두 revision에 다 있어 옮겨지고(구성이 바뀌면 재생성) 기본값을 쓰지 않는다.
- **c5a-D2 엔진 component 참조:** 부분의 VM 열쇠는 Sparks가 아닌 엔진 component도 갖는다 — 짝 지은 엔진 component를 가리키던 VM Ref 값도 `RemapObjects`가 새 component로 옮긴다.
- **c5a-D3 처리기 쌍:** `Restore`에 넘기는 쌍에 짝 지은 부분이 들어가므로 다른 Actor component가 옛 component(root 밖)에 붙어 있었으면 새 component에 다시 붙는다(World `WorldRegenerationRemap` 옮김 표).
- **보고:** `regeneratedParts`·`regenerationDroppedParts`, 재생성 로그 뒤 "Sparks reload carried {Parts} declared components …" Info 줄(있을 때만), 되살리기 Warning에 버린 부분 수. 처리기 `Capture` 거부 문구는 실행 중 더한 component(EI6c5c)를 적는다.
- **시험(`ScriptWorld/Tests/ScriptWorldComponentRegenerationTests.cpp`):** `ScriptWorld_ReloadKeepsOwnedComponentsInPlace`(필드 추가 — 재생성 0·같은 Actor·같은 Gear·값·새 필드 기본값 5), `ScriptWorld_RegenerationAddsOwnedComponent`(Sparks Spare·엔진 Lamp 추가 — 재생성 1·짝 1·값 이동 2·Gear 값 42·Spare 기본값·Watcher 참조가 새 Gear·다음 tick), `ScriptWorld_RegenerationDropsRemovedComponent`(Gear 삭제 — 버린 부분 1·선언 0), `ScriptWorld_RegenerationRebasesComponentClass`(Counter 기반 변경 — Rig 재생성·Gear 값·새 기반 필드 기본값·참조).

### 32.50 EI6c5b 상세 — 엔진 필드 옮기기(개정 284)

2026-12-15 코드·UE 확인:

- 재생성은 지금 Sparks 필드(VM 값)와 World 기록(root 변환·부착·owner·instigator·켜짐)만 옮긴다. 엔진 객체 안 필드(Actor·component의 반사 필드 — 태그, component 설정 등)는 새 객체에서 클래스 기본값이다.
- UE 5.8 `UEngine::CopyPropertiesForUnrelatedObjects`(`UnrealEngine.cpp` 18589행)는 옛 객체와 subobject를 `FObjectWriter`로 직렬화해(`ArNoDelta = !bDoDelta` — 재인스턴스는 delta: archetype과 다른 속성만) 새 객체에 `FObjectReaderWithReplacement`로 읽고 교체 표로 참조를 바꾼다. Transient 속성은 직렬화하지 않는다.
- Core에는 기준과 다른 위치 찾기(`AcquireObjectBaseline` — 선언 subobject는 subobject 기본값 레코드, `FindChangedFields`), 최상위 필드 값 분리(`CaptureUndoValue` — 값, `CaptureUndoReferences` — 강한 참조 필드), 원자 교환(`EditObjects.cpp` `SwapTarget` — `ApplyUndo`의 준비·교환 단계)이 있다. 필드 codec decode는 생성 트랜잭션(공개 전 객체)에만 쓴다.

결정:

- **c5b-D1 대상:** 재생성 뿌리와 짝 지은 부분(c5-D4)의 엔진 객체 안 필드다. 스크립트 필드(ExternalFieldStorage — VM이 옮긴다)는 빼고, 선언 subobject 소유 필드·소유 목록(`SubobjectList`)·Root(`SubobjectRoot`)·부착 부모(`SubobjectAttach`)는 새 graph가 만들므로 빼며, Transient 필드도 뺀다(UE 직렬화와 같다).
- **c5b-D2 고를 필드:** 옛 객체 값이 그 노드 기준(`AcquireObjectBaseline` — 옛 revision 기준)과 다른 최상위 필드다(`FindChangedFields` 위치의 첫 단계 — 멤버 경로는 그 최상위 필드로 올린다, UE delta와 같다). 기준 레코드가 없는 타입(`ClassDefaultsReason` — 레코드 없는 정상 타입)은 대상 필드 전부다. 새 객체 타입에 같은 FieldId·같은 값 형식 필드가 없으면 그 필드는 버린다(보고).
- **c5b-D3 시점:** 값 분리는 시작(종료 전 — 옛 객체가 살아 있다)에 VM 값 보관과 함께 한다. 쓰기는 끝에서 VM 값 복원 뒤·처리기 `Restore` 앞이다 — World 기록(변환·부착·owner)이 그 뒤에 덮고, 참조 교체(`ReplaceReferences`)가 그 뒤라 옛 묶음 객체를 가리키던 옮긴 값도 새 객체로 바뀐다.
- **c5b-D4 Core 쓰기:** `AssignDetachedValues(registry, access, object, fields, values, references…) → Result<EditOutcome>` — `ApplyUndo`의 준비·교환(`SwapTarget`)과 필드 Apply를 쓰되 undo 의미(`IsApplyingUndo`·`AfterUndo`·`OnUndoApplied`)는 없다. 필드 통지는 내지 않는다(reload 보존 규칙 — c-D2와 같다, 새 객체는 아직 `FinishSpawning` 전이다). 오류는 `ApplyUndo` 준비 규칙과 같다(대상 하나 — 실패면 아무것도 쓰지 않는다).
- **c5b-D5 실패:** 분리 실패(할당 등)는 시작 거부다(옛 객체를 끝내기 전 — reason). 쓰기 실패는 그 객체의 엔진 필드만 잃는다(Error 로그 — 객체는 잃지 않는다).
- **c5b-D6 보고:** `regenerationFields`(옮긴 엔진 필드 수)·`regenerationFieldsDropped`(새 타입에 없거나 형식이 달라 버린 필드 수), 재생성 로그 줄에 붙인다.
- **시험:** Core `AssignDetachedValues`(값·참조 필드, 통지 없음, 다른 객체로 옮김, 형식 다름 거부, 죽은 대상). ScriptWorld — 재생성 Actor의 바꾼 엔진 필드(예: 태그)와 짝 지은 component의 바꾼 엔진 필드가 옮겨지고 바꾸지 않은 필드는 새 기본값, 옮긴 참조 필드가 묶음 객체를 가리키면 새 객체로.

### 32.51 EI6c5a2 — EI6c4e·c5a 리뷰 반영(개정 285)

- **c5a2-D1 소유 Ref 옮김(32.49절 c5a-D1 정정):** 소유 component 필드(`let X = Component(...)`)는 쓰기 bit가 없으므로 제자리 옮김이 "쓴 필드만 옮김" 규칙으로 기본값(초안 null)을 써서 기존 instance의 VM 소유 Ref가 null이 됐다. 기본값 합성은 초안을 둔 Ref 자리를 표시하고(`Defaults::drafted`), 옮김은 그 자리를 쓰기 bit 없이도 옛 값(선언 subobject handle)으로 옮긴다. 기본값 합성은 초안 기록만 열고 캡처 표지(`capturing_`)는 켜지 않는다 — host 호출을 막지 않는다(c5a 전과 같음, 캡처하지 않는 클래스의 `$init` 거부를 피한다).
- **c5a2-D2 보관 놓기(32.48절 c4e-D3 정정):** `ReleaseKept`는 되풀이마다 `TypeRegistry::CollectRetired`를 먼저 부른다 — 수거 없이는 공유 기록이 놓은 revision이 남아 되풀이가 효과가 없었다.
- **c5a2-D3 표지 정리:** 집합 추가의 item 보관이 할당 실패면 뿌리와 Sparks 부분의 `regenerating` 표지를 지운다(그 item은 거부 정리가 보지 못한다).
- **c5a2-D4 새 클래스 동결:** `Attach`는 공유 번호 찾기 전에 등록 문맥 기록(이번 reload가 더한 클래스 — 확정 전이라 `ClassForHandle`이 못 찾는다)이 종료 동결 목록에 있는지 본다(Warning·Busy — 32.44절 c4c-D1).
- **c5a2-D5 보고:** `regeneratedParts`는 `Finish`까지 마친 뿌리의 짝만 센다.
- **시험:** Rig `Seen`(Tick에서 `Gear.Value`를 읽는다)을 더했다 — 제자리 R2 뒤 Gear 값을 바꾸고 tick하면 `Seen`이 따라온다(소유 Ref 유지), Grow·Rebase 재생성 뒤 새 Gear를 읽는다(VM Ref 옮김), Grow 값 이동 3.
- **남은 시험(EI6c5e 묶음):** 엔진 부분의 VM 옮김(엔진 component를 가리키던 Sparks 필드), 중첩 엔진 선언 subobject, 거부 경로(Sparks 아닌 뿌리·목록에 없는 subobject·부분 있는 되돌리기), 공유 사슬과 소유 component, 부분 `$init` fault·값 복원 실패, 할당 실패 표지 정리, Core `ReadDeclaredSubobjects`의 끝난 owner.

### 32.52 EI6c5b 정정 — World 재생성 기록이 맡는다(개정 286)

2026-12-15 코드 확인(32.50절을 구현 자리에 맞춘다):

- 재생성 처리기(`ScriptWorldRegeneration`)의 `Capture`는 시작(종료 전)에, `Restore`는 VM 값 복원·부분 옮김 뒤·참조 교체 앞에 불린다 — 32.50절 c5b-D3의 시점과 같다. 엔진 필드는 엔진 객체(World Actor graph)의 것이므로 runtime이 아니라 World 재생성 기록이 분리·쓰기를 맡는다.
- Actor의 엔진 상태 필드 중 `components`(소유 목록)·`rootComponent`(Root)·`entityGuid`, SceneComponent `attachParent`·`attachSocket`·`mobility`는 ReadOnly이고 편집 노출이 없다 — 새 graph·World 기록이 다시 만드는 불변식 상태라 옮기면 부착·소유가 깨진다.

결정:

- **c5b-D1 정정(대상 필드):** 32.50절 제외 목록(스크립트 외부 필드·선언 subobject 소유·목록·Root·부착 필드·Transient)에 이벤트 필드(`FieldKind::Event`)와 엔진이 유지하는 상태 필드(ReadOnly이면서 편집 노출이 `Edit`가 아닌 필드)를 더한다. 편집 노출된 ReadOnly 필드(태그·tick 설정·변환·가시성 등 — setter로 바꾸는 사용자 상태)는 옮긴다.
- **c5b-D3 정정(자리):** `World::CaptureActorRegeneration`이 Actor와 그 선언 subobject(`ReadDeclaredSubobjects` 너비 우선)마다 대상 필드를 분리해 `ActorRegenerationRecord::fields`(`ActorRegenerationFields` — 옛 객체, 값 필드·상자, 참조 필드·참조 기록, 필드 모양)에 둔다. 값 상자가 Unsupported(강한 참조를 담은 값)면 참조 기록(`CaptureUndoReferences`)으로, 그것도 Unsupported면 그 필드는 분리하지 않고 버린 수로 센다(Warning 한 줄 — 객체·필드). 그 밖의 분리 실패는 `Capture` 실패(시작 거부 — c5b-D5)다. `RestoreActorRegeneration`은 owner·부착 복원보다 먼저 기록마다 remap한 새 객체(remap이 그대로 돌려주면 짝 없는 부분 — 그 필드는 버린 수)에 쓴다. 참조 기록은 쓰기 전에 remap으로 묶음의 옛 객체를 새 객체로 바꾼다(`UndoReferenceValue::ReplaceTargets` — 끝난 옛 객체는 묶음 게시의 대상 재확인에서 실패한다). weak 값은 뒤의 참조 교체가 바꾼다.
- **c5b-D2 보충(형식):** 새 객체 타입에 같은 FieldId 필드가 없거나 모양(`FieldKind`·값·원소·키 형식·원소 상한)이 다르면 그 필드는 버린다.
- **c5b-D4 보충:** `AssignDetachedValues(registry, access, const UndoTarget&) → Result<void>`(`EditObjects.h` — 대상 하나). 모양 검사·편집 진입 검사·적용 중 Busy는 `ApplyUndo`와 같고, 교환 뒤 Apply hook만 부른다(필드 통지·`AfterUndo`·관찰자 없음). 값 상자는 잡은 필드 레코드를 기억하고 붙이기는 레코드 동일성을 본다 — 타입마다 상속 필드도 레코드가 따로라(등록이 깊게 복사) 옛 revision 타입에서 잡은 상자는 새 타입에 붙지 않는다. 그래서 대상 타입의 같은 FieldId·같은 모양 필드에 상자를 다시 묶고(C++ 형식·크기는 붙이기 thunk가 대조한다), 없으면 NotFound, 모양이 다르면 TypeMismatch다. 성공하면 상자·참조 기록은 바꾸기 전 새 객체 값을 담는다(버린다).
- **c5b-D5 보충:** 쓰기 실패는 Error 로그("Engine fields of regenerated object #… were not carried …")로 그 객체의 필드만 잃고 `Restore`는 계속한다.
- **c5b-D6 정정(보고 경로):** `RestoreActorRegeneration`의 `ActorRegenerationFieldOutcome&`(written·dropped·lost) out 인자, 처리기 `Restore`의 `ScriptRegenerationRestoreReport&`(fields·droppedFields) out 인자로 runtime 보고 `regenerationFields`·`regenerationFieldsDropped`에 더한다. 재생성 Info 줄에 붙인다.
- **시험 보충:** Core `AssignDetachedValues`(값·참조 필드를 다른 같은 타입 객체로, 통지·관찰자 없음, 모양 다름 InvalidArgument, 죽은 대상, 적용 중 Busy). World `CaptureActorRegeneration`·`RestoreActorRegeneration`의 필드 옮김(태그·component 태그, 엔진 상태 필드 제외, 짝 없는 부분 버림). ScriptWorld — 재생성 Rig의 바꾼 `tags`·Gear의 `componentTags`가 옮고, 바꾸지 않은 필드는 새 기본값, 보고 수.

### 32.53 EI6c5b 구현 — 엔진 필드 옮기기(개정 287)

- **Core(`EditObjects.h`):** `AssignDetachedValues(registry, access, const UndoTarget&)` — 대상 하나의 준비·원자 교환(`SwapTarget`)과 Apply만(필드 통지·`AfterUndo`·관찰자·`IsApplyingUndo` 없음, 적용 중 Busy). 값 상자는 잡은 필드 레코드를 기억하고 붙이기가 레코드 동일성을 보므로(타입마다 상속 필드도 레코드가 따로다) 대상 타입의 같은 FieldId·같은 모양 필드에 다시 묶는다(`PathRunner::RebindBox` — C++ 형식·크기는 붙이기 thunk가 대조). 빈 상자 InvalidArgument, 대상 타입에 없는 값 필드 NotFound, 모양 다름 TypeMismatch. `ApplyFields`에 통지 여부 인자. 시험 `UndoReferences_AssignDetachedValuesToOtherObject`(값·참조 셋을 같은 타입 새 객체로, 관찰자 없음, 상자에 쓰기 전 값)·`UndoReferences_AssignDetachedValuesRejects`(인자 거부, 빈 상자, 다른 타입 NotFound, 죽은 참조 대상 — 원자, 적용 중 Busy).
- **World(`ActorRegeneration.h`·`WorldActorRegeneration.cpp`):** `ActorRegenerationFieldOutcome`, 에디터 데이터 빌드의 `ActorRegenerationFieldShape`·`ActorRegenerationFields`, 기록의 `fields`·`unrecordedFields`. `CaptureActorRegeneration`은 Actor와 선언 subobject(너비 우선)마다 옮길 필드(32.52절 c5b-D1)를 기준과 비교해 분리한다(값 상자 → Unsupported면 참조 기록 → 그것도 Unsupported면 Warning·버린 수). `RestoreActorRegeneration(…, ActorRegenerationFieldOutcome* fields = nullptr)`는 owner·부착 복원 앞에 remap한 새 객체마다 맞는 필드만 골라(모양 대조) 참조 기록을 remap한 뒤 `AssignDetachedValues`로 쓴다. 실패는 Error("Engine fields of regenerated object #… were not carried …")와 lostObjects다. 시험 `ActorRegeneration_EndSpawnRestoreRoundTrip`에 label 옮김·엔진 상태 필드(components·rootComponent·entityGuid) 제외·결과 수.
- **ScriptRuntime:** `ScriptRegenerationRestoreReport`와 처리기 `Restore`의 report 인자, 보고 `regenerationFields`·`regenerationFieldsDropped`(합산·Info 줄 "Sparks reload carried {Fields} engine fields …").
- **구현에서 확인한 것:** Sparks 클래스 타입은 클래스 기본값 레코드가 없어(c5b-D2 "기준 없음") 옮길 필드 전부가 옮겨진다 — Actor label·tickSettings·enabled·tags, Component tickSettings·enabled·componentTags.
- **시험(ScriptWorld):** `ScriptWorld_RegenerationCarriesEngineFields`(Grow — Rig label·Gear 끈 활성이 새 객체로, 새 Spare는 켜짐, 옮긴 수 7·버린 수 0), `ScriptWorld_RegenerationDropsEngineFieldsOfRemovedComponent`(Shrink — 지운 Gear의 3필드 버림).

### 32.54 EI6c5c 상세 — 실행 중 더한 component(개정 288)

2026-12-15 코드·UE 확인:

- 실행 중 `AddComponent`로 더한 component(출처 Default·Runtime — 선언 subobject 아님)가 재생성 집합에 들면 처리기 `Capture`가 Unsupported다("components added at run time are not yet — EI6c5c"). Sparks component 클래스(ScriptableComponent 파생)를 native Actor에 더하는 일이 흔하므로 막힌 경로다.
- 재생성하는 Actor의 실행 중 component는 `EndActorsForRegeneration`이 Actor와 함께 끝내고 새 Actor에는 없다 — 원인 로그 없이 사라진다(c-D5 "새 Actor로 옮긴다"가 아직 없다).
- World에는 component를 Constructed로 두고 hook을 미루는 경로가 Actor 생성 중(`FinishSpawning`)뿐이다. 깨어 있는 Actor의 `AddComponent`는 곧바로 등록·OnAwake·OnEnable까지 간다(`AdvanceComponent`). 즉시 끝내기는 `MarkComponentDestroy`·`DestroyComponentNow`(정리 round의 component 처리)다.
- UE 5.8 `FBlueprintCompileReinstancer::ReplaceObjectHelper`(`KismetReinstanceUtilities.cpp` 2238행)는 component를 **단독으로** 바꾼다: 옛 component 등록 해제, 같은 Outer(소유 Actor)에 새 클래스 객체, `CopyPropertiesForUnrelatedObjects`, 소유 Actor의 component 목록 갱신(`ResetOwnedComponents`)과 construction script 재실행 예약, 등록. 부착 자식 배열은 속성 복사로 옮는다. Actor를 바꿀 때(`ReplaceActorHelper`)의 instance component는 instancing graph 복사로 새 Actor에 새로 생긴다.

결정:

- **c5c-D1 단위:** 실행 중 component가 재생성 집합에 들 때 소유 Actor가 집합에 없으면 component 단독 재생성이다(UE `ReplaceObjectHelper`) — 소유 Actor는 그대로 두고 같은 Actor에 새 component를 만든다. 소유 Actor가 집합에 있으면(뿌리 — 직접이거나 선언 subobject에서 올라와) Actor graph 재생성이 그 component를 다시 만든다(c5c-D4). 소유 Actor 클래스가 Sparks가 아니어도 단독 재생성은 된다(Actor는 바뀌지 않는다).
- **c5c-D2 World component 재생성 API(`World.h` — Actor 재생성 API와 같은 순서·규칙):**
  - `CaptureComponentRegeneration(component, ComponentRegenerationRecord&)` — 읽기만: 소유 Actor·타입·소유 목록 안 자리·켜짐·Actor root였는지, SceneComponent면 부착 부모(어느 Actor든)·socket·상대 transform·부모 자식 목록 안 자리, 이 component에 붙은 component 전부(같은 Actor 것 포함 — component가 바뀌므로)의 socket·상대 transform·자리, 엔진 필드(c5b — 이 component와 그 선언 subobject 너비 우선). 오류: 이 World 장부의 component가 아니면 StaleHandle, 파괴 대기(소유 Actor 포함) Destroyed, Constructed InvalidArgument, 할당·필드 분리 오류.
  - `EndComponentsForRegeneration(components)` — 붙은 자식을 월드 transform 지키며 뗀 뒤 즉시 끝낸다(정리 round의 component 처리와 같은 hook 순서 — Disable·Destroy, 이유 Destroyed; Actor root였으면 root를 비운다). 허용 자리·먼저 모두 검사·오류는 `EndActorsForRegeneration`과 같다.
  - `AddComponentForRegeneration(actor, type, record)` — `AddComponent`의 생성·이름·규칙·기록·소유 간선까지 하고 hook 단계(`AdvanceComponent`)는 미룬다(Constructed). 소유 목록 안 자리는 기록한 자리다(범위 밖이면 끝).
  - `RestoreComponentRegeneration(component, record, remap, user, fields*)` — 엔진 필드(c5b와 같은 규칙) → 켜짐 → root였으면 Actor root로 → 부착 부모(remap)·socket·상대·자리 → 자식 다시 붙이기(remap — 같이 재생성되는 자식은 건너뜀). Constructed가 아니면 InvalidArgument.
  - `FinishComponentRegeneration(component)` — 소유 Actor가 깨어 있으면 `AdvanceComponent`(등록·OnAwake·OnEnable, OnStart는 다음 시작), Constructed Actor면 그 Actor의 `FinishSpawning`이 맡는다. 실패는 `AddComponent`처럼 component를 정리한다.
- **c5c-D3 처리기:** `ScriptWorldRegeneration`의 기록은 Actor 기록 또는 component 기록이다. `Capture`는 Actor면 Actor 기록, 이 World 장부의 component면 component 기록이다(그 밖 StaleHandle은 지금처럼 Unsupported). `End`·`Spawn`·`Restore`·`Finish`·`Discard`는 기록 종류로 나눈다(`End`는 Actor 목록과 component 목록을 각각 — component 먼저). Actor 재생성 쌍 표(`WorldRegenerationMove`)에 component 쌍도 들어간다.
- **c5c-D4 Actor graph의 실행 중 component:** 재생성 Actor의 실행 중 component(소유 목록에서 선언 subobject를 뺀 것, 목록 순서)는 Actor 부분 목록에 실행 중 부분으로 더한다(Sparks instance면 `regenerating` 표지, VM 값 보관). 끝에서 새 Actor를 만든 뒤 부분마다 `AddComponentForRegeneration(새 Actor, 그 타입 — 지금 revision)`으로 다시 만들고 component 기록(c5c-D2)으로 되쓴다 — 짝은 옛 handle 대 새 handle이다(SubobjectGuid가 없다). Sparks 부분은 뿌리와 같은 값 규칙(c5-D4), 쌍은 c5-D5와 같다. 다시 만들기 실패는 그 부분만 잃는다(Error 로그·버린 부분 수).
- **c5c-D5 보고:** 단독 재생성 component는 `regenerated`·`regenerationLost`에 센다(뿌리 item). 실행 중 부분은 `regeneratedParts`·`regenerationDroppedParts`에 더한다.
- **c5c-D6 나눔:**
  - EI6c5c1 — World component 재생성 API와 World 시험(c5c-D2).
  - EI6c5c2 — 처리기·runtime의 component 단독 재생성(c5c-D1·D3·D5) — 소유 Actor도 집합에 있으면 c5c3 전까지 Unsupported.
  - EI6c5c3 — Actor graph의 실행 중 component(c5c-D4).
- **시험:** World — component 기록(부착·자식·root·자리·필드), 즉시 종료(hook·자식 월드 위치 유지·root 비움), 지연 추가(hook 없음·자리), 되쓰기(부모·자식·root·켜짐·필드), 끝내기(hook·Tick 참여), 검사 오류(불변). ScriptWorld — native Actor에 더한 Sparks component의 기반 변경(단독 재생성 — 같은 Actor, 값·부착·참조 이동·보고), Sparks Actor에 더한 Sparks·엔진 component가 Actor 재생성 뒤 새 Actor에 다시 생김(값·부착·쌍).

### 32.55 EI6c5c1 구현 — World component 재생성 API(개정 289)

2026-12-15 구현(c5c-D2):

- **World(`World.h`·`ActorRegeneration.h`·`WorldActorRegeneration.cpp`):** `ComponentRegenerationRecord`(옛 component·타입·소유 Actor·자리·켜짐·root·scene·부착 부모·socket·상대·자리·붙은 component 전부, 에디터 데이터 빌드의 엔진 필드)와 `CaptureComponentRegeneration`·`EndComponentsForRegeneration`·`AddComponentForRegeneration`·`RestoreComponentRegeneration`·`FinishComponentRegeneration`. 엔진 필드 도우미(c5b)는 기록 대신 필드 배열·버린 수를 받게 나눠 Actor·component 기록이 같이 쓴다.
- **`AddComponentAt`(비공개):** `AddComponent` 본체를 옮겨 자리와 hook 진행 여부를 받는다. 레코드 목록 자리로 옮기고 Actor 배열에는 그 뒤 레코드 원소 바로 앞에 넣는다(Actor 배열엔 로드된 null 원소가 더 있을 수 있다 — 끝이면 `AddReference` 그대로).
- **정한 것:** 끝내기는 붙은 component를 같은 Actor 것까지 KeepWorld로 뗀다(이 component만 끝난다). 새 타입이 SceneComponent가 아니면 root·부착·자식 다시 붙이기를 건너뛰고 Warning이다(성공). 생성 끝은 소유 Actor가 깨지 않았으면 아무것도 하지 않는다(`FinishSpawning`이 진행한다).
- **시험(World):** `ActorRegeneration_ComponentRoundTrip`(꺼진 arm — 자리 1, 같은 Actor 자식 tip·다른 Actor root rider, Destroy hook만, 자식 월드 위치 유지, 같은 자리 Constructed 생성, 부모·socket·자식 순서·상대 값·꺼짐·필드, 생성 끝 Initialized·hook 없음, 정리 대기 없음), `ActorRegeneration_ComponentRootRestored`(다른 Actor socket에 붙은 root — root 비움·되쓰기·OnEnable), `ActorRegeneration_ComponentChecksLeaveWorldUnchanged`(StaleHandle·Destroyed·Constructed, 목록 검사 불변, Constructed 아닌 되쓰기·생성 끝, remap 없음, 깨지 않은 Actor는 `FinishSpawning`이 진행).

### 32.56 EI6c5b2 — c5a2·c5b 리뷰 반영(개정 290)

2026-12-15 리뷰(36f940821·8bf3d2f09 — must 없음)를 반영한다.

결정·구현:

- **c5b2-D1 참조 필드는 필드마다 쓴다:** 옮긴 참조 기록 하나의 대상이 끝난 객체(짝 없이 끝난 부분 — Shrink로 지운 Sparks 부분, 재생성되지 않은 옛 component 아래 객체 등)면 그 객체의 묶음 게시 전체가 실패해 값 필드까지 잃었다. 값 필드는 한 묶음, 강한 참조 필드는 필드마다 `AssignDetachedValues`를 부른다. StaleHandle·Destroyed는 그 필드만 버린다(Warning — 필드 이름·원인), 그 밖의 실패는 그 필드를 잃는다(Error).
- **c5b2-D2 잃은 수는 필드 수:** `ActorRegenerationFieldOutcome::lostObjects` → `lost`(쓰기 실패로 잃은 필드 수). `ScriptRegenerationRestoreReport::lostFields`, 보고 `regenerationFieldsLost`, Info 줄 "({Dropped} dropped, {Lost} lost)".
- **c5b2-D3 필드 수는 생성 끝에 센다:** 처리기 Restore 결과를 item별로 두고(`ScriptRegenerationItem::fields`) 생성을 끝내면 옮긴 수로, 되쓰기·생성 끝 실패로 잃은 새 객체면 그 객체에 쓴 필드를 잃은 수로 센다(c5a2-D5 부분 수와 같은 규칙).
- **c5b2-D4 Constructed 객체에 Apply:** 재생성 필드 쓰기가 Constructed 새 객체에 타입의 적용 hook(편집 효과)을 부른다는 계약을 `World::RestoreActorRegeneration`·`AssignDetachedValues` 주석에 적는다(엔진 hook은 효과를 미뤄 둘 뿐 — FinishSpawning이 값을 읽는다).
- **c5b2-D5 다시 묶기 되돌리기:** `AssignDetachedValues`는 모든 상자를 먼저 검사한 뒤 묶고, 교환이 실패하면 처음 필드로 되돌린다(실패 뒤 상자가 새 revision 스키마를 가리키지 않는다 — "아무것도 쓰지 않는다" 계약).
- **32.52 정정:** 시험 목록의 "모양 다름 InvalidArgument"는 TypeMismatch다(32.53과 코드).
- **32.51 보충:** `defaultsOf`가 살아 있는 instance를 self로 `$init`을 돌리므로 `$init` 안 host 부작용(태그 추가·spawn 등)이 살아 있는 객체에 적용된다(c5a 이전부터의 동작 — EI6c5b3 기본값 레코드가 생기면 그 레코드에서 기본값을 읽어 이 실행을 없앤다).
- **남김 — EI6c5b3 Sparks 클래스 기본값 레코드:** 소유 component가 있는 Sparks 클래스는 런타임 참조 칸(XF-D35, `referenceSlotCount != 0`)이 있어 Core 기본값 builder가 레코드를 만들지 않는다(ManualFields). 그래서 c5b의 기준 비교가 없어 편집 노출 엔진 필드를 늘 옛 값으로 덮는다 — 선언 component 인자·`$init` 초안이 정한 엔진 필드 기본값을 고친 reload가 기존 instance에 반영되지 않는다(32.50 "바꾸지 않은 필드는 새 기본값"·UE 옛 CDO 비교와 어긋남). EI6c5b3에서 임시 인스턴스가 참조 칸·외부 저장소를 갖게 하고 subobject 기본값 기록 모드(f9-D5 — 지금 Unsupported)를 host hook에 더해 레코드를 만든다. 상세는 c5b3 착수 때 적는다(c5c2보다 먼저).
- **시험:** World `ActorRegeneration_ReferenceFieldsRemapOrDropAlone`(같은 묶음 대상은 새 component로, 끝난 대상 필드만 버림 — 값 필드는 옮김), `ActorRegeneration_FieldsRebindToAnotherType`(RegenScene → SceneComponent 다시 묶기 경로), ScriptWorld 두 시험에 잃은 수 0.

### 32.57 EI6c5b3 상세 — 소유 component가 있는 Sparks 클래스의 기본값 레코드(개정 291)

2026-12-15 코드 확인(32.56절 남김 항목):

- Core 기본값 builder(`ObjectSerialization/Private/ClassDefaults.cpp`)는 런타임 참조 칸이 있는 타입(`referenceSlotCount != 0` — Sparks 클래스의 소유 component 칸, XF-D33)을 ManualFields로 거부한다. 임시 인스턴스가 native 크기(`ops.size`)라 칸이 없기 때문이다. 선언 subobject 레코드 builder도 칸 있는 소유 클래스를 같은 이유로 거부한다.
- 칸 필드 함수표(`MakeReferenceSlotFieldOps`)의 encode는 범용 `EncodeThroughFieldValue`라 원본 모드(Registry 밖 임시 인스턴스)에서 Unsupported다.
- host의 subobject 기본값 hook(`ScriptClasses` `SubobjectDefaults`, f9-D5)은 기록 모드(Transaction null)에서 Unsupported다. 경로 쓰기 대상(`PathTarget`)에 Registry 밖 객체 뿌리가 없다(게시 객체·staged·struct 값·상자뿐).
- 결과: 소유 component가 있는 Sparks 클래스와 그 선언 subobject는 기준이 없다 — c5b 재생성은 편집 노출 엔진 필드를 늘 옛 값으로 덮고(선언 component 인자의 기본값을 고친 reload가 기존 instance에 반영되지 않음), 저장은 차이 대신 전부 저장이고, 클래스 기본값 대조(`ProbeDefaults`)는 건너뛴다.
- UE: 블루프린트 클래스는 늘 CDO와 component template(SCS·inherited)을 가진다. 재인스턴스(`CopyPropertiesForUnrelatedObjects`)의 delta는 옛 CDO와 비교한다.

결정:

- **c5b3-D1 임시 인스턴스 저장소:** 기본값 builder의 임시 인스턴스는 Registry와 같은 저장소다 — `detail::ObjectStorageSize`·`ObjectStorageAlignment`로 할당하고, 생성 직후 기반 위치를 기록하고(`TypeLease::RecordObjectOffset` — 다르면 함수표 오류 InvalidArgument), 칸을 null로 채운다(Registry 생성과 같은 순서). 칸 있는 타입의 ManualFields 거부를 없앤다(생성 코덱 표지 검사는 그대로). 선언 subobject 레코드도 같다.
- **c5b3-D2 칸 필드의 원본 모드 encode:** 칸 필드 함수표는 전용 encode를 싣는다 — 원본 모드는 임시 인스턴스의 칸(생성 직후 null — 기록 모드는 칸을 쓰지 않는다)을 null 참조로 쓴다(레코드의 참조 기본값은 null만 — 그래프 저장과 같은 U32 0). 원본 모드 밖은 지금처럼 범용 경로다.
- **c5b3-D3 경로 뿌리 `PathTarget::Raw(object, lease)`:** Registry 밖 객체(기록 모드 임시 인스턴스) 하나다 — subobject 기본값 hook이 손 함수표에서 경로로 값을 쓰려고 쓴다(Prefab 10.6절 기록 모드). 규칙은 staged와 같은 생성 쓰기다(ReadOnly 쓰기 허용, setter·편집 hook·통지 없음). 객체 참조 쓰기는 null만 받는다(non-null은 InvalidArgument — 기본값은 참조를 담지 못한다), 객체 밖 필드(instance가 없다)·준비 사본 stage는 Unsupported다. Registry 인자는 타입 조회·이름 pool용으로 그대로 받고 객체는 Registry로 찾지 않는다.
- **c5b3-D4 host hook 기록 모드:** 소유 객체 handle이 없으므로 hook을 가진 클래스 기록(`DeclaringType().Ops().externalInstance.context`)의 캡처 초안을 쓴다(공유 타입의 revision마다 초안이 같다 — 32.23절). 엔진 필드 인자는 `ReplayFieldWrite`를 `PathTarget::Raw(subobject, 그 lease)`로 재생한다. Sparks 필드 인자(f9-D9 local 쓰기 — VM instance가 없다)가 있는 소유 component는 기록할 수 없다: hook이 Unsupported를 돌려 레코드가 없다(지금과 같은 "기준 없음" — 원인은 Info 한 줄). VM Ref 자리 쓰기는 instancing 모드만이다.
- **c5b3-D5 효과:** 소유 component가 있는 Sparks 클래스가 클래스·선언 subobject 레코드를 가진다. c5b 재생성은 기준과 같은 필드를 옮기지 않아 새 revision의 기본값(바뀐 component 인자 포함)이 적용된다(32.50절). 저장은 차이 저장이 되고, `ProbeDefaults`의 소유 component 건너뛰기를 없앤다(WorldOnly 클래스는 지금처럼 탐침이 없다).
- **c5b3-D6 나눔:**
  - EI6c5b3a — Core: D1·D2·D3, 시험(칸 있는 손 함수표 타입의 클래스·subobject 레코드, 칸 필드 null encode, Raw 경로 쓰기 — 값·ReadOnly·null 참조·non-null 거부·객체 밖 Unsupported).
  - EI6c5b3b — ScriptRuntime: D4·D5, 시험(ScriptWorld — 소유 component 인자 기본값을 바꾼 reload가 기존 instance에 새 기본값, 바꾼 값은 옮김, 옮긴 수 갱신, Sparks 필드 인자 클래스는 기준 없음, 저장 왕복).

### 32.58 EI6c5b3a·c5b3b 구현 — 소유 component가 있는 Sparks 클래스의 기본값 레코드(개정 292)

구현하며 정한 것(32.57절 결정의 정정 포함):

- **D1 정정 — 기반 위치는 기록하지 않는다.** 임시 인스턴스(`ConstructDefaultsInstance`)는 `ObjectStorageSize`·`ObjectStorageAlignment`로 할당하고 칸을 null로 채운다. 타입 레코드의 기반 위치(`RecordObjectOffset`)는 쓰지 않는다. 첫 기록은 Registry 첫 생성이 GC 참조 위치 표를 다시 정하는 신호라서, 레코드 만들기가 먼저 기록하면 그 신호가 사라진다. 이미 기록된 위치와 다르면 Registry 생성과 같은 Fatal이다. 칸 주소는 저장소 시작 + `ReferenceSlotStart`로 직접 계산한다.
- **D2:** 칸 필드 함수표에 전용 encode(`EncodeSlot`)를 둔다. 원본 모드에서는 null 참조 FieldValue를 쓰고, 그 밖에서는 범용 경로를 탄다.
- **D3 정정 — Raw의 참조 쓰기는 모두 Unsupported다.** 강한·weak 참조 필드와 강한·weak 참조를 담은 struct 쓰기가 해당한다. null도 받지 않는다. 경로 thunk로 참조를 쓰려면 Registry 간선이 필요하기 때문이다. 다음도 Unsupported(NoPathAccess)다:
  - 객체 밖 필드(읽기 포함)
  - 런타임 참조 칸 필드(경로 thunk 없음)
  - 참조 자리·준비 사본·원소 준비물

  ReadOnly 쓰기는 받는다. setter·통지·생존 검사는 없다.
- **새 진단 `ClassDefaultsReason::SubobjectHookUnsupported`:** 기록 모드 hook이 Unsupported를 돌려주면 선언 subobject 레코드가 없는 정상 소유 클래스로 본다(`IsClassWithoutDefaults` 참, 기억함). 진단 타입은 소유 클래스다. 이 경우 기준이 없으므로 차이 대신 전부 저장한다.
- **D4 보완:**
  - 기록 모드 기록은 `ClassForRegistry(declared, nullptr, true)`로 고른다. 클래스 기본값 원본 load와 같은 "클래스를 가진 첫 runtime" 기록이다. 등록 문맥 기록에는 캡처 초안이 없을 수 있다.
  - 기록 모드 검사는 `ClassForHandle`보다 먼저 한다. 임시 소유 객체에는 handle이 없다.
  - `ReplayFieldWrite`는 `PathTarget`을 받아 Staged와 Raw 둘 다 다룬다.
  - host의 종류별 쓰기(컨테이너·Optional·수학·struct·aggregate)는 Raw를 Staged와 같은 생성 쓰기로 처리한다(`ScriptHost::IsConstructionTarget`).
  - Raw에서 단일 참조 인자가 null이면 쓸 것이 없어 성공이다. 임시 인스턴스의 참조는 처음부터 null이다.
  - non-null 참조, 참조 원소·키 값은 로그 없이 Unsupported를 돌려준다. hook이 원인 Info 한 줄을 남기고 그 클래스는 레코드가 없다. Sparks 필드 인자도 같다.
- **D5:** `ProbeDefaults`에서 소유 component 클래스를 건너뛰던 분기를 없앴다.
- **효과(시험으로 확인):**
  - 재생성이 옮기는 엔진 필드는 기준과 다른 것뿐이다. c5b 시험의 기대값이 Actor 4·Component 3에서 각 1로 바뀌었다(label·enabled만 바꿈).
  - 기준과 같던 인자 값은 새 revision의 인자 기본값을 받는다.
  - 새 Actor의 차이에는 정체성·구조 필드(entityGuid·components·소유 칸)만 남는다.
- 시험:
  - Core: `ClassDefaults_ReferenceSlotTypeHasRecord`(vfptr base 포함, Registry 그래프 저장 byte와 같음, 기반 위치 미기록), `ClassDefaults_ReferenceSlotOwnerSubobjectRecords`(Raw hook), `ClassDefaults_RefusingSubobjectHookHasNoRecord`, `PropertyPath_RawTargetRules`, `ExternalFieldPath_RawTargetUnsupported`.
  - ScriptWorld: `ScriptWorld_OwnedComponentDefaultsRecords`, `ScriptWorld_RegenerationAppliesNewComponentArgumentDefault`.
- 함께 고친 것: `ClassDefaults_FingerprintGolden` 표에 EI6c2c(WeakObjectRefFixture)와 CU1g(EditorMetaFixture)가 더한 fixture 클래스 줄을 반영했다.

### 32.59 EI6c5c2 구현 — 실행 중 component 단독 재생성(개정 293)

2026-12-15 구현(c5c-D1·D3·D5):

- **처리기(`ScriptWorldRegeneration`):** 기록은 Actor 기록 목록과 component 항목 목록(기록·새 component)이다. `Capture`는 `CaptureActorRegeneration`이 StaleHandle이면 `CaptureComponentRegeneration`을 부르고, 둘 다 StaleHandle이면 Warning 뒤 Unsupported다(원인 문구에서 "EI6c5c" 꼬리를 뺐다). 모두 기록한 뒤 component의 소유 Actor가 Actor 기록에 있으면 Warning("regenerated together with its owning Actor") 뒤 Unsupported다(c5c3 전까지 — 아무것도 끝내지 않는다). `End`는 component 목록을 먼저 `EndComponentsForRegeneration`, 그 뒤 Actor 목록을 `EndActorsForRegeneration`으로 끝낸다(두 허용 자리 검사가 같아 component만 끝나고 Actor 끝내기가 자리로 실패하지는 않는다). `Spawn`은 `AddComponentForRegeneration(소유 Actor, 타입, 기록)`, `Restore`는 같은 옮김 표(묶음 쌍·Actor root 쌍)로 `RestoreComponentRegeneration`, `Finish`는 `FinishComponentRegeneration`, `Discard`는 `EndComponentsForRegeneration`(실패 Error 로그)이다. runtime은 handle 일반이라 바꾸지 않았다 — 단독 재생성 component는 뿌리 item으로 `regenerated`·`regenerationLost`에 센다(c5c-D5).
- **c5c2-D1 자리 계산(리뷰 반영 — 8f05266af should 3):** `AddComponentForRegeneration`의 `record.position`은 지금 목록 번호다. 같은 Actor의 component 여럿을 끝낸 뒤 다시 만들 때 runtime의 item 순서가 기록 자리 오름차순이라는 보장이 없으므로, 처리기가 같은 Actor에서 같이 끝냈고 아직 만들지 않은(만들기에 실패했거나 버린 것 포함) 앞 component 수만큼 줄여 넘긴다. `Discard`는 항목의 새 handle을 비워 뒤 계산에서 빠진 것으로 센다. `World.h` 주석에 이 계약을 적었다.
- **시험(ScriptWorld, `ScriptWorldRuntimeComponentRegenerationTests.cpp`):** `ScriptWorld_RegenerationReplacesRuntimeComponentAlone`(native Actor의 [Head, Counter, Tail] — Counter 기반 변경: 같은 Actor·같은 자리, 옛 handle 끝남, Sparks 값·꺼짐(엔진 필드 1)·새 기반 필드 기본값, Watcher 참조가 새 component로, 보고 1·0), `ScriptWorld_RegenerationKeepsRuntimeComponentOrder`(같은 Actor의 Counter 둘 — 원래 순서·값), `ScriptWorld_RegenerationRefusesRuntimeComponentWithOwner`(Sparks Rig과 그 실행 중 Counter가 함께 바뀜 — Unsupported·원인 Warning·불변). 부착(SceneComponent)은 Sparks component가 ScriptableComponent 파생뿐이라 World 시험(32.55절)이 맡는다.

### 32.60 EI6c5b4 — c5c1·c5b2·c5b3 리뷰 반영(개정 294)

2026-12-15 리뷰(8f05266af·4c6117267·b01aa4527·2576d66af — must 없음)를 반영한다. should 3(같은 Actor component 여럿의 다시 만들기 자리)은 EI6c5c2(32.59절 c5c2-D1)에서 반영했다.

결정·구현:

- **c5b4-D1 미룬 캡처는 기억하지 않는다:** 준비 모드로 등록한 Sparks 클래스 기록은 초안 캡처·대조를 적용 뒤로 미룬다. 그 사이(등록 뒤 적용 전, 아직 적용하지 않은 공유 사슬 runtime의 기록을 `AnySharedRecord`가 고른 경우)의 선언 component 기본값 레코드 요청은 "캡처 없음" Unsupported(`SubobjectHookUnsupported` — 그 revision 동안 기억)가 되어 레코드 없음이 굳었다. 기록에 `captureDeferred`(준비 모드 등록에서 참, 적용 뒤 캡처에서 거짓)를 두고 참이면 hook 기록 모드가 Busy를 돌려준다(기억하지 않는 일시 실패 — 다음 요청이 다시 만든다). 캡처를 시도한 뒤의 초안 없음(NeedsInit·대조 실패)은 결정적이라 그대로 Unsupported다.
- **c5b4-D2 Raw 상자 붙이기도 참조 검사:** Raw 대상의 참조 거부가 `IsMutation`만 보아 `PathPrepareAttach`(Attach)로 weak 참조·참조를 담은 struct 상자를 붙일 수 있었다(32.58절 D3와 다름 — non-null이면 encode가 계약 위반으로 실패해 기억된다). Raw에서는 Attach도 쓰기로 보고, 참조 키(Map·Set 키가 참조)도 참조로 센다. `PathTarget.h` 문서를 맞췄다.
- **c5b4-D3 기록 모드 subobject lease는 만든 lease:** `RecordSubobjectDefaults`가 `types_->Acquire`로 subobject lease를 다시 얻으면 임시 인스턴스를 만든 뒤 등록된 다른 revision일 수 있다. `SubobjectDefaultsContext`·`ApplySubobjectDefaults`가 기록 모드의 표 순서 lease(`subobjectTypes`)를 받고 `SubobjectType(index)`로 내준다(instancing 모드는 nullptr). 클래스 기본값 임시 집합이 자기 lease를 넘긴다.
- **c5b4-D4 작은 것:** `ReplayFieldWrite`의 Raw 조기 반환 경로도 `lastFault_`를 먼저 비운다.
- **남긴 것(nit — 동작 변화 없음):** 기반 클래스 hook의 거부도 진단 타입은 소유 클래스다(어느 사슬 hook이 거부했는지는 Info 로그가 말한다). Raw의 `ValueAllocator`는 Registry ObjectAllocator다(게시 객체와 같은 값 allocator — 임시 인스턴스 수명 안에서만 쓴다). root component를 끝내면 같은 Actor 자식도 KeepWorld로 떼고 되쓰기가 다시 붙인다 — 되쓰기·생성 끝이 실패하면 새 component를 버리고 자식은 뗀 채(월드 위치 유지)로 남는다(소유 Actor root는 빈 채, 원인 Error 로그).
- **시험:** Core `PropertyPath_RawTargetRules`에 상자 붙이기(값 struct 상자 성공, weak 참조 상자 Unsupported)를 더했다. c5b4-D1의 적용 전 구간은 reload 내부 순서라 시험으로 열 수 없다 — 기존 ScriptWorld·Script 시험 전부가 동작 불변을 확인한다.

### 32.61 EI6c5b5 — c5c2·c5b4 리뷰 반영(개정 295)

2026-12-15 리뷰(a8ba7aa86·19810bf95 — must 없음)를 반영한다.

결정·구현:

- **c5b5-D1 component·Actor 함께 끝내기:** 처리기 `End`가 component 목록과 Actor 목록을 따로 끝내면 Actor 쪽 대상 검사(StaleHandle·Destroyed)가 component를 끝낸 뒤에야 돌아, 끝나는 component의 Destroy hook이 묶음의 Actor에 파괴를 요청하면 Actor 끝내기가 실패했다 — 처리기 계약("실패하면 아무것도 끝내지 않는다")이 깨지고 runtime은 끝난 component의 instance를 떼지 못한다. World에 `EndForRegeneration(actors, components)`를 두어 허용 자리와 두 목록 검사를 먼저 모두 하고(`CheckRegenerationEnd`), component → Actor 순서로 끝낸다(`EndComponentsNow`·`EndActorsNow` — 검사 없는 본체, 앞 hook이 낸 파괴 요청은 대기일 뿐이라 묶음의 Actor도 끝낸다). `EndActorsForRegeneration`·`EndComponentsForRegeneration`은 같은 검사·본체를 쓴다. 처리기 `End`는 이 함수 하나를 부른다.
- **c5b5-D2 미룬 캡처가 남으면 크게:** 확정한 기록이 모두 적용 뒤 캡처를 지나는지는 코드 구조(`stage.classes` 전부가 `fresh`)에 기댄다. 캡처 반복 뒤 `classes_`에 `captureDeferred`가 남으면 계약 위반 Error 로그 뒤 끈다(그 기록은 캡처 없음 — 선언 component 기본값 레코드 없음으로 기억된다, 끝없는 Busy가 되지 않는다).
- **c5b5-D3 Raw InstancedStruct 통째 붙이기 거부:** 필드 통째 InstancedStruct 상자는 담긴 타입을 경로가 모른다(끝 struct가 비었다 — 참조를 담았는지 볼 수 없다). Raw Attach면 Unsupported다(멤버 단계로 들어간 끝은 담긴 struct로 검사한다).
- **c5b5-D4 문서:** 기록 모드의 `subobjectTypes`는 필수다(`SubobjectDefaultsContext`·`ApplySubobjectDefaults` 주석). 처리기 `Spawn` 자리 계산의 전제(끝난 component의 hook은 파괴를 요청할 뿐 목록에서 바로 빼지 않는다)는 World 끝내기 규칙과 같다.
- **시험:** World `ActorRegeneration_EndsComponentsAndActorsTogether`(파괴 대기 Actor·component 아닌 handle이면 아무것도 끝내지 않음, component Destroy hook이 묶음 Actor 파괴를 요청해도 함께 끝남 — component hook 먼저), Core `PropertyPath_RawTargetRules`에 InstancedStruct 통째 상자 Unsupported. 처리기 단위의 생성 순서 강제(자리 내림차순)는 처리기가 비공개라 ScriptWorld 시험(같은 Actor component 둘)으로 대신한다.

### 32.62 EI6c5c3 상세 — Actor graph의 실행 중 component(개정 296)

2026-12-15 코드 확인:

- 재생성 집합은 reload 등록 중(`ScriptReloadClasses` — 기반 변경 instance·배치 변경 클래스 instance)에 instance마다 `RegenerationRoot`로 뿌리를 찾아 item을 만든다. 실행 중 component(출처 Default·Runtime)는 자기 뿌리다. 집합을 다 만든 뒤 `BeginRegeneration`이 처리기 Capture를 부른다.
- runtime은 World를 모른다 — Actor의 component 목록은 처리기만 안다. Sparks 부분의 VM 값 보관·복원·참조 교체는 runtime(부분 목록)이 하고, 엔진 쪽 생성·되쓰기는 처리기가 한다.
- 지금 Actor 재생성은 `EndForRegeneration`이 실행 중 component를 Actor와 함께 끝내고 새 Actor에는 없다(c5c2는 소유 Actor와 함께면 거부).

결정(c5c-D4 구체화):

- **c5c3-D1 처리기 인터페이스:** `ScriptRegenerationHandler`에 두 가상 함수를 더한다(기본 구현은 실행 중 부분 없음).
  - `ListRuntimeParts(root, Array<ObjectHandle>& parts)` — 뿌리가 이 처리기가 다시 만드는 Actor면 그 실행 중 component(소유 목록에서 선언 subobject — 출처 ClassSubobject — 와 파괴 대기를 뺀 것, 목록 순서)를 parts에 더한다. 그 밖의 뿌리는 아무것도 더하지 않는다. 읽기다.
  - `FreshRuntimePart(oldPart)` — 소유 Actor의 `Spawn` 뒤 그 실행 중 부분을 대신하는 새 component다(다시 만들지 못했으면 null).
- **c5c3-D2 runtime 흡수:** 재생성 집합을 다 만든 뒤(`BeginRegeneration` 직전 — 등록·배치 변경 집합까지 모두) item마다 `ListRuntimeParts`로 실행 중 component를 받아 그 item의 부분으로 더한다: 부분 표지 `runtime`, 부모 없음, SubobjectGuid 없음, 타입·VM 열쇠·Sparks 여부, Sparks면 재생성 표지. 그 component가 자기 item(자기 클래스가 바뀌어 단독 뿌리였다)이면 그 item을 집합에서 빼고 부분으로 옮긴다. 더한 부분마다 선언 subobject를 너비 우선으로 잇는다(부분의 부분 — 짝은 기존 c5-D4 규칙). 흡수 실패(목록·할당·읽기)는 reload 거부다(되돌리기는 기존 거부 정리).
- **c5c3-D3 처리기 기록:** `Capture`는 Actor 기록마다 같은 실행 중 component 목록의 component 기록을 부분 항목(소유 Actor 표지)으로 둔다(단독 항목과 구별 — `End`·`Spawn`·`Restore`가 받는 객체는 item뿐이다). 실행 중 component는 Actor 끝내기가 함께 끝낸다.
- **c5c3-D4 다시 만들기:** `Spawn`(Actor)은 새 Actor를 만든 뒤 부분 항목마다 옛 목록 순서로 `AddComponentForRegeneration(새 Actor, 그 타입 — 지금 revision, 기록)`을 목록 끝 자리로 부른다(UE `ReplaceActorHelper`가 instance component를 클래스 component 뒤에 다시 만드는 것과 같이 — 선언 component 사이에 있던 자리는 지키지 않는다). 실패는 그 부분만 잃는다(Error 로그 — 타입·원인, runtime이 버린 부분으로 센다, 엔진 필드는 버린 수).
- **c5c3-D5 되쓰기:** `Restore`(Actor)는 Actor 기록 뒤 부분 항목마다 `RestoreComponentRegeneration`(같은 옮김 표 — 묶음 쌍이 먼저, Actor root 쌍은 옛 root가 묶음 쌍에 없을 때만)이다. 부분 되쓰기 실패는 그 Actor item 실패다(선언 component 되쓰기 실패와 같다 — 새 Actor를 버린다). 생성 끝은 새 Actor의 `FinishSpawning`이 Constructed component까지 진행한다.
- **c5c3-D6 runtime 짝:** `CarryRegenerationParts`는 `runtime` 부분의 새 객체를 `FreshRuntimePart`로 얻고(선언 subobject 대조 대신), 그 아래 선언 부분은 기존처럼 새 부모의 선언 subobject와 짝 짓는다. 보고는 부분 수(`regeneratedParts`·`regenerationDroppedParts`)다.
- **c5c3-D7 c5c2 거부:** 단독 component 항목의 소유 Actor가 집합에 있는 일은 흡수 뒤 생기지 않는다 — 처리기 검사는 계약 위반 Error 뒤 Unsupported로 둔다.
- **시험(ScriptWorld):** Sparks Actor Rig에 실행 중 Head(SceneComponent)·Counter(Sparks)·Tail(SceneComponent, Head에 부착)을 더하고 Rig 기반 변경 — 새 Rig에 Head'·Counter'·Tail'이 순서대로, Counter' 값·꺼짐, Tail' 부모 Head', Watcher 참조 Counter', 부분 3. Rig과 Counter가 함께 바뀌면(c5c2 거부 시험을 바꾼다) Counter' 새 기반 필드 기본값·Rig 새 기반 필드.
- **구현(2026-12-15):** `ScriptRegeneration.h`(`ListRuntimeParts`·`FreshRuntimePart` 기본 구현), `ScriptRegenerationPart::runtime`, runtime `ListRegenerationParts`를 `AppendDeclaredParts`(한 단계)·`ExpandRegenerationParts`(너비 우선)로 나누고 `AbsorbRuntimeParts`(재생성 시작 직전 — 실패는 등록 되돌리기 뒤 거부), `CarryRegenerationParts`의 실행 중 부분 짝. 처리기는 component 항목에 소유 Actor 표지(`owner`)를 두고 단독 항목 찾기(`FindComponent`·`FindFreshComponent`·자리 계산)는 표지 없는 것만 본다. 실행 중 목록은 `Actor::Components()`에서 출처 ClassSubobject·파괴 대기를 뺀다(Actor가 아닌 뿌리 — TypeMismatch·StaleHandle — 는 없음). 옮김 표의 Actor root 쌍은 옛 root가 묶음 쌍에 없을 때만 더한다. 다시 만들지 못한 부분의 엔진 필드는 `Restore`에서 버린 수로 센다.
- **시험:** `ScriptWorld_RegenerationCarriesRuntimeComponents`(Rig 기반 변경 — 새 Rig에 Head'·Counter'·Tail' 순서, Tail' 부모 Head', Counter' 값·꺼짐, Watcher 참조, Rig 값·새 기반 필드, 옛 Counter 끝남, 부분 3·버린 0), `ScriptWorld_RegenerationCarriesChangedRuntimeComponent`(Rig·Counter 함께 — 단독 뿌리 Counter를 부분으로 옮김, Counter' 새 기반 필드 기본값). c5c2 거부 시험은 이 시험으로 바꿨다.

### 32.63 EI6c5d 상세 — 다른 객체의 native handle 옮기기(개정 297)

2026-12-15 코드·UE 확인:

- 엔진 객체 참조 교체(`ReplaceReferences`)는 반사 필드만 본다. `ROCKS_NATIVE()` handle은 반사 밖이라 재생성된 객체를 가리키던 다른 객체의 handle이 옛 객체(끝남 — stale)에 남는다. World: Actor `owner_`·`instigator_`(·`level_` — Level은 재생성되지 않는다), Component `owner_`. Gameplay·Ai·Navigation: Controller `pawn_`·`playerState_`, Pawn `controller_`·`playerInputComponent_`·`playerState_`, PlayerState `pawn_`, GameState `playerStates_`, GameDirector `gameState_`, LocalPlayer `owner_`·`playerController_`, PlayerController `localPlayer_`·`cameraDirector_`·`inputStack_`·`actorComponents_`, AiController `brain_`·`blackboard_`·`perceptionComponent_`·`gameplayTasks_`, PathFollowingComponent `navMovement_`·`destinationActor_`·`hitPawn_` 등, CharacterMovementComponent `movementBase_` 등, MovementComponent `updatedComponent_`·`volumeSubscribedComponent_`, BehaviorTree·Blackboard·CameraDirector·NavLinkCustomComponent의 handle.
- UE 5.8은 재생성 뒤 `FArchiveReplaceObjectRef`로 모든 객체의 UPROPERTY 참조를 바꾼다(`Owner`·`Instigator`·`Controller`·`Pawn`이 모두 UPROPERTY다). Rocks native handle에는 대응 경로가 없다.
- Component `owner_`는 늘 소유 Actor다: 재생성 Actor의 component는 Actor와 함께 끝나고(실행 중 component는 c5c3로 새 Actor에 다시 만든다) 단독 재생성 component의 소유 Actor는 남는다 — 남는 component의 `owner_`가 재생성된 객체를 가리키는 일은 없다.

결정:

- **c5d-D1 가상 함수:** `Actor`와 `Component`에 `virtual uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept`(바꾼 handle 수)를 둔다. native handle을 가진 클래스는 재정의해 handle마다 `remap`을 부르고 다르면 바꾼 뒤 기반 클래스 것을 부른다. 계약: 값만 바꾼다(hook·통지·검사 없음 — 재생성 짝은 일대일이라 소유 고리 같은 불변식이 깨지지 않는다), 소유 스레드, World가 부를 때만. `Actor` 기본은 `owner_`·`instigator_`, `Component` 기본은 아무것도 하지 않는다(위 근거).
- **c5d-D2 World:** `World::RemapRegeneratedHandles(remap, user) → Result<uint32>` — 이 World 장부의 모든 Actor(생성 중 Constructed 포함)와 그 component 목록에 c5d-D1을 부르고 바꾼 수를 더한다. 허용 자리는 재생성 끝내기와 같다(Tick·hook 안 Busy — 스크립트 프레임 끝 단계는 된다). remap이 null이면 InvalidArgument.
- **c5d-D3 처리기·runtime:** `ScriptRegenerationHandler::ReplaceHandles(Span<const ScriptRegenerationPair> pairs) noexcept`(기본 없음)를 둔다. runtime은 재생성 끝의 참조 교체 단계(엔진 `ReplaceReferences` 뒤, VM remap 앞)에서 모든 빌드에서 부른다(native handle은 에디터 데이터와 무관하다). World 처리기는 쌍으로 해시 표(옛 → 새)를 만들어 `RemapRegeneratedHandles`를 부르고, 실패는 Error 로그("native handles … still point at the ended objects")다.
- **c5d-D4 다른 모듈:** Gameplay·Ai·Navigation 클래스의 재정의는 그 모듈 몫이다(Engine Components에 알린다 — 위 목록). 재정의가 없는 handle은 지금처럼 stale로 남는다.
- **시험:** World — 재생성 Actor를 owner·instigator로 가리키는 다른 Actor가 새 Actor를 가리킴, 시험 Actor 재정의 handle이 옮음, 바꾼 수, 짝 없는 handle 그대로, 허용 자리 Busy·remap null. ScriptWorld — native Actor의 owner인 Sparks Actor를 재생성하면 owner가 새 Actor다.
- **구현(2026-12-15):** `ActorRegenerationRemap`은 `WorldTypes.h`로 옮기고 handle 하나를 바꾸는 `RemapRegenerationHandle`(바꾸면 1)을 둔다. `Component`(기본 0)·`Actor`(`owner_`·`instigator_`) 재정의, World `RemapRegeneratedHandles`(장부의 Actor handle과 component 목록 — 허용 자리 검사는 재생성 끝내기와 같은 `RegenerationPlaceAllowed`), `ScriptRegenerationHandler::ReplaceHandles`(runtime은 쌍이 있으면 엔진 `ReplaceReferences` 다음에 모든 빌드에서 부른다), World 처리기의 해시 표 옮김.
- **시험:** `ActorRegeneration_RemapsNativeHandles`(owner·instigator·재정의 handle 3개 옮김, 짝 밖 handle 그대로, remap null InvalidArgument, 다시 부르면 0), `ScriptWorld_RegenerationCarriesRuntimeComponents`에 native Actor의 owner가 새 Rig으로 옮는 확인을 더했다. Tick 안 Busy는 재생성 끝내기 시험(같은 검사 함수)이 덮는다.

### 32.64 EI6c5c4 — c5c3 리뷰 반영(개정 298)

2026-12-15 리뷰(ac1ff7fb4 — must 없음, should 2·nit 5):

- **c5c4-D1 편집 World의 등록만 한 component:** 편집 World(`WorldKind::Editor` — LevelPackage 6.6절 LP-W9)의 component는 등록까지만 진행해 상태가 Constructed로 남는다. `CaptureComponentRegeneration`은 Constructed를 생성 중으로 보고 InvalidArgument를 내 편집 World의 실행 중(Strata에서 더한) component가 있는 Actor의 R3 reload 전체가 거부됐다. 소유 Actor가 등록만 한 상태(`registeredOnly`)이고 component가 등록됐으면 기록한다(생성 중이 아니다). 새 component의 되쓰기·생성 끝은 그대로다(새 component는 Constructed·미등록 — 생성 끝은 등록까지만 한다).
- **c5c4-D2 실행 중 root:** 옛 Actor의 root가 실행 중 component면(`SetRootComponent`로 바꾼 것) 새 Actor의 클래스 root를 그 자리(부모·상대 transform)에 두면 잘못이다 — 그 자리는 새 실행 중 root가 받는다. `RestoreActorRegeneration`은 옮김 표가 옛 root를 새 root가 아닌 객체로 옮기면(옛 root가 짝 지은 다른 부분이다) root 자리 되쓰기를 건너뛴다(부분의 `RestoreComponentRegeneration`이 root·자리를 둔다).
- **c5c4-D3 함께 재생성된 자식:** `RestoreComponentRegeneration`은 함께 재생성된 자식(옮김 표가 다른 객체로 옮기는 자식)도 새 자식을 기록한 자리(socket·상대 transform·자리)로 이 새 component에 붙인다. 선언 component(클래스 root 등)가 실행 중 component 아래에 붙어 있던 것은 자기 기록이 없어 이 자리 말고는 되쓸 곳이 없다. 자기 기록이 있는 자식(다른 부분·다른 Actor root)은 같은 값을 두 번 쓴다(`RestoreAttachment`는 같은 값이면 결과가 같다). 실패(새 자식이 생성 실패로 정리됐거나 SceneComponent가 아님)는 그 자식만 떨어진 채 두고 Warning이다. 선언 component가 실행 중 component 아래가 아니었으면(떨어져 있었으면) 클래스 기본 자리에 남는다.
- **c5c4-D4 nit:** `ListRuntimeComponents`는 파괴 대기만 빼고 다른 상태 읽기 실패는 올린다(조용히 빼지 않는다). `AdvanceComponents`(FinishSpawning의 component 진행)의 실패는 외부 통로 fault(그 경로가 이미 로그를 낸다)가 아니면 Warning을 낸다(정리된 component — 재생성 부분이면 다시 만든 component가 생성 끝에서 사라졌다는 뜻이다). runtime 흡수의 item 찾기는 옛 객체 → item 해시 표로 한다(부분마다 item 전체를 훑지 않는다). 처리기 기록 배열의 예약 설명을 고친다(실행 중 부분은 예약 뒤에 늘어난다).
- **c5c4-D5 비대칭(스펙 명시):** 부분 다시 만들기 실패는 그 부분만 잃고(Actor는 온전하다), 부분 되쓰기 실패는 Actor item 실패다(반쯤 되쓴 component가 새 Actor에 붙어 있으면 부착·root 불변식이 깨질 수 있다 — 선언 component 되쓰기 실패와 같이 새 Actor를 버린다).
- **시험(World):** 편집 World Actor의 등록만 한 component 기록·끝내기·다시 만들기·생성 끝(등록됨, Constructed), 실행 중 root 아래 클래스 root가 붙은 Actor의 재생성(새 실행 중 root가 root·옛 자리, 클래스 root는 그 아래 옛 상대 값).
- **구현(2026-12-15):** `CaptureComponentRegeneration`의 Constructed 검사(소유 Actor `registeredOnly`·component `IsRegistered`면 기록), `RestoreActorRegeneration`의 root 자리 건너뛰기(옮김 표가 옛 root를 새 root도 자기 자신도 아닌 객체로 옮길 때), `RestoreComponentRegeneration`의 함께 재생성된 자식 붙이기(실패는 Warning), `AdvanceComponents` 실패 Warning, `ListRuntimeComponents` 상태 읽기 오류 올리기, `AbsorbRuntimeParts`의 `HashMap<ObjectHandle, usize>`.
- **시험:** `ActorRegeneration_EditWorldComponentRoundTrip`(편집 World — 등록만 한 component 기록·끝내기·다시 만들기·생성 끝 뒤 등록·Constructed·부착, 미등록은 여전히 InvalidArgument), `ActorRegeneration_RuntimeRootKeepsClassRootBelow`(실행 중 root R 아래 클래스 root — 새 R'이 root·(0,0,40), 새 클래스 root는 R' 아래 (5,0,40)). 관계없는 기존 실패: `CreationOrigin_RuntimeComponentsNotSaved`(PF5b 이후).

### 32.65 EI6c5d2 — c5d 리뷰 반영(개정 299)

2026-12-15 리뷰(0e0d4614b — must 없음, should 2·nit 4)와 World 모듈 native handle 전수 확인:

- **c5d2-D1 계약 보강:** 기본은 값만 바꾼다. 부수 상태(구독·Tick 간선·물리 joint)가 handle에 묶인 칸은 값 교체 대신 그 클래스의 setter 경로로 새 객체에 다시 건다(UE `FArchiveReplaceObjectRef` 뒤 재등록과 같은 결과). setter는 객체를 만들거나 끝내지 않고 게임 hook을 부르지 않는 것만 쓴다(장부를 도는 중이다). 부르는 자리의 새 객체는 아직 생성 끝 전(Constructed)이다 — setter가 받는 상태여야 한다.
- **c5d2-D2 World 모듈 표**(c5d-D4가 다른 모듈로 잘못 적은 MovementComponent 포함):

| 클래스 · 칸 | 처리 |
| --- | --- |
| Actor `owner_`·`instigator_` | 값(c5d) |
| Actor `level_` | 없음 — Level은 재생성되지 않는다 |
| Component `owner_` | 없음 — 늘 살아 있는 소유 Actor(c5d) |
| SceneComponent `parent_`·`children_` | 없음 — 부착 기록 되쓰기가 맡는다(c5b·c5c4-D3) |
| SceneComponent `physicsVolume_` | 값 — 새 볼륨은 같은 자리다(통지 없음) |
| MovementComponent `updatedComponent_`·`volumeSubscribedComponent_`·`volumeSubscription_` | setter `SetUpdatedComponent` — 구독·Tick 간선을 새 대상에 다시 건다(옛 대상의 구독은 옛 객체와 함께 사라졌다) |
| MovementComponent `overlapIgnoreActors_` | 없음 — OverlapTest마다 다시 채우는 scratch |
| NavMovementComponent `pathFollowingAgent_` | 값(상대 PathFollowingComponent의 `navMovement_`는 Ai 몫) |
| ProjectileMovementComponent `homingTarget_` | 값 |
| PhysicsConstraintComponent `overrideComponents_`·`targets_`·`subscribed_` | `overrideComponents_` 값, 대상이 바뀌면 `InitComponentConstraint`(다시 찾고 새 body를 기다린다) |
| PhysicsHandleComponent `grabbedComponent_` | 잡은 대상이 재생성되면 `ReleaseComponent`(옛 body의 joint는 이어 쓸 수 없다 — Warning) |
| PrimitiveComponent `moveIgnoreActors_`·`moveIgnoreComponents_` | 값(목록 원소마다) |
| PrimitiveComponent `overlappingComponents_`, PhysicsVolume `touchingComponents_` | 없음 — 끝나는 component의 등록 해제가 overlap을 끝내고 새 component의 등록이 다시 잰다 |
| PrimitiveComponent `weldRoot_` | 없음 — 끝나는 root가 용접을 풀고, 다시 붙일 때 용접은 부착 되쓰기 규칙을 따른다 |
| PhysicsSpringComponent `childrenScratch_` | 없음 — scratch |
| HitResult `component`·`actor` | 없음 — 지난 충돌의 기록(값 사본)이다 |

- **c5d2-D3 Actor·Component가 아닌 객체:** LocalPlayer 같은 World 장부 밖 객체는 World가 돌 수 없다. `World::AddRegenerationHandleListener(listener, owner)`·`RemoveRegenerationHandleListener(listener, owner)`를 둔다 — `RegenerationHandleListener = uint32 (*)(void* owner, ActorRegenerationRemap remap, void* user) noexcept`(바꾼 수). `RemapRegeneratedHandles`는 장부를 돈 뒤 등록 순서로 부르고 수를 더한다. 오류: null listener InvalidArgument, 같은 (listener, owner) 두 번 AlreadyExists, 없는 것 지우기 NotFound, 옮기기 중(listener 안) 더하기·지우기 Busy. 소유자(GameInstance 등 — LocalPlayer를 가진 쪽)가 World에 붙을 때 더하고 떨어질 때 지운다(Gameplay 몫 — Engine Components에 알린다). c5d-D4 목록의 LocalPlayer는 이 경로다.
- **c5d2-D4 nit:** 장부의 handle을 빌리지 못하면(장부 불변식 위반) 센 뒤 Warning 하나를 낸다(조용히 0으로 더하지 않는다). `RemapRegenerationHandles`는 protected다(World friend — 아무 코드나 Tick 중 owner 고리 검사를 우회하지 못하게). 처리기는 옮김 표(쌍 + 짝 없는 옛 Actor root → 새 root)를 해시 표로 한 번 만들어 `Restore`와 `ReplaceHandles`가 함께 쓴다(쌍 목록이 같으면 다시 만들지 않는다 — Restore의 O(n·m) 제거, native handle도 짝 없는 root를 옮긴다).
- **c5d2-D5 실패 설명(c5d-D3 보강):** 참조 교체(`ReplaceReferences`·`ReplaceHandles`)는 생성 끝(`Finish`) 앞이라 생성 끝이 실패해 정리된 새 객체도 다른 객체의 handle에 들어간다. 옛 객체도 이미 끝났으므로 어느 쪽이든 stale이다(정리된 새 객체를 가리킨다는 것만 다르다 — 그 item은 잃은 수로 보고된다).
- **시험:** World — Component 재정의 경로(RegenScene handle이 바뀐 수에 든다), 생성 중(Constructed) Actor의 handle도 옮음, hook 안 `RemapRegeneratedHandles` Busy, MovementComponent·ProjectileMovementComponent가 가리키던 component 재생성(updated·homing이 새 component, 새 component의 physicsVolumeChanged 구독, Tick 뒤에도 유지), listener(더하기·중복·지우기·옮기기 수). ScriptWorld — instigator도 옮음. 해시 표 OOM의 Error 로그 경로는 실패 주입 allocator가 처리기 안쪽에 닿지 않아 시험하지 않는다.
- **구현(2026-12-15):** `RegenerationHandleListener`(WorldTypes.h), World `AddRegenerationHandleListener`·`RemoveRegenerationHandleListener`·옮기는 중 Busy 표지, `RemapRegeneratedHandles`의 빌리기 실패 수 Warning과 listener 호출, `Actor`·`Component` 가상 함수 protected, 재정의: SceneComponent(`physicsVolume_`), MovementComponent(`SetUpdatedComponent` — 실패면 Warning 뒤 해제), NavMovementComponent(`pathFollowingAgent_`), ProjectileMovementComponent(`homingTarget_`), PhysicsConstraintComponent(`overrideComponents_`, 대상이 바뀌면 `InitComponentConstraint`), PhysicsHandleComponent(`ReleaseComponent` Warning), PrimitiveComponent(이동 무시 목록). 처리기 `BuildMoves`(쌍 목록 포인터·수로 다시 쓰기, Reset이 비운다)가 Restore·ReplaceHandles 공용 해시 표다.
- **시험:** `ActorRegeneration_RemapsNativeHandles` 확장(RegenScene 재정의, 생성 중 Actor, listener 더하기·중복·NotFound·null·안쪽 Busy·지운 뒤 안 불림 — 바뀐 수 6), `ActorRegeneration_ChecksLeaveWorldUnchanged`에 hook 안 `RemapRegeneratedHandles` Busy, `ActorRegeneration_MovementFollowsRegeneratedComponent`(updated·homing이 새 component, 새 component 구독, Tick 뒤 유지 — 바뀐 수 2), ScriptWorld `CarriesRuntimeComponents`에 instigator.

### 32.66 EI6c5e1 — 값 타입 revision과 종료(c4d-D6 확인, 개정 300)

2026-12-15 코드 확인:

- 종료 hook(재생성 끝내기의 Disable·Destroy)이 값 타입(Sparks enum·struct) 새 revision lease를 오래 쥐는 엔진 경로를 찾았다. ScriptRuntime는 엔진 `InstancedStruct`를 다루지 않는다(Sparks struct 값을 엔진 쪽 일반 칸에 넣는 host 경로가 없다). host의 struct lease(`ScriptHostContainer`의 배열 변환·이벤트 struct 인자)는 호출 동안만 쥐거나 엔진 struct만 받는다. Sparks 클래스 필드의 struct 값은 객체 자기 메모리(클래스 revision이 쥔 struct revision 배치)에 쓴다. 바뀐 struct를 쓰는 클래스는 같은 reload의 새 revision이라 종료 동결(c4c-D1)이 새 객체를 막는다. 그래서 종료 뒤 거부(공유 사슬 거부·VM 적용 실패)의 `UndoValueTypes`가 `RevertRevision` Busy로 Fatal이 되는 경로는 없다.

결정:

- **c5e1-D1:** 순서는 바꾸지 않는다. 엔진 쪽에 Sparks 값 타입 lease를 오래 쥐는 새 경로(예: Sparks struct를 `InstancedStruct` 칸에 쓰기)를 더할 때는 종료 동결과 같이 재생성 끝내기 동안 staged revision lease를 거부해야 한다. 그 경로의 스펙에 이 조건을 적는다. 지금 `RevertRevision` 실패 Fatal(원인 로그)은 계약 위반 표시로 둔다.
- **시험:** `ScriptWorld_ShareRegeneration*`의 프로그램에 struct `Pace`(다음 revision이 필드를 더한다)와 Walker `Last: Pace`를 더하고, Disable이 `Last = Pace(...)`를 쓴다. 성공(두 World 재생성 — 값 타입 확정)과 거부(main이 Walker를 끝낸 뒤 side 거부 — 값 타입 되돌리기, 다시 만든 Walker의 `Last.Step`은 캡처 값 1)가 Fatal 없이 지나간다.

### 32.67 EI6c5d3 — c5c4·c5d2 리뷰 반영(개정 301)

2026-12-15 리뷰(81678fa1e·e246a5d9f — must 없음, should 2·nit 5):

- **c5d3-D1 잃은 자식:** 함께 재생성하다 앞 단계(Spawn·값 되쓰기)에서 잃은 item은 쌍에 없어 옮김 표가 끝난 옛 객체를 돌려준다. Actor·component 되쓰기의 자식 붙이기가 그 끝난 자식(StaleHandle·Destroyed)을 만나면 Warning 뒤 건너뛴다(부모 item까지 잃지 않는다). 살아 있는 자식을 붙이지 못한 것만 실패다.
- **c5d3-D2 setter 경로의 게임 상태:** c5d2-D1의 setter 경로는 부수 상태(구독·Tick 간선·joint)만 다시 걸고 게임 상태(Tick 켜짐·transform·설정)를 바꾸지 않는다. MovementComponent는 `SetUpdatedComponent` 대신 `RetargetForRegeneration`(구독·Tick 간선만 — Tick 켜짐 자동 갱신·평면 붙이기·볼륨 추적 설정 없음, UE `FArchiveReplaceObjectRef`가 포인터만 바꾸는 것과 같은 결과)을 쓴다. 바꾼 수는 handle이 바뀌면 1이다(실패 경로가 없다).
- **c5d3-D3 옮김 표 캐시:** 같은 버퍼·수여도 쌍마다 표 값을 확인해 다르면 다시 만든다(runtime이 버퍼를 다시 채우는 순서 불변식에 기대지 않는다).
- **c5d3-D4 SceneComponent가 아닌 실행 중 root:** 옛 root가 옮겨 간 새 객체가 SceneComponent가 아니면(새 revision에서 바뀌었다) 그 되쓰기가 root를 두지 않으므로 클래스 root를 옛 root 자리에 둔다(c5c4-D2의 건너뛰기는 SceneComponent일 때만).
- **c5d3-D5 다시 부르기:** listener 안에서 `RemapRegeneratedHandles`를 다시 부르면 Busy다(바깥 listener 순회가 깨지지 않게).
- **c5d3-D6 문구:** `AdvanceComponents` Warning은 "did not finish spawning"이다(등록 상태 읽기 실패처럼 이 경로가 지우지 않은 경우도 있다).
- **시험:** `ActorRegeneration_LostChildKeepsParent`(Actor 기록 자식·component 기록 자식이 끝난 채 쌍에 없어도 두 되쓰기 성공), `ActorRegeneration_MovementFollowsRegeneratedComponent`에 게임이 끈 Tick 유지, `ActorRegeneration_RemapsNativeHandles`에 listener 안 재호출 Busy, `ActorRegeneration_RemapsMoveIgnoreLists`(BoxComponent 이동 무시 Actor·component). 물리 장면이 필요한 PhysicsConstraint·PhysicsHandle 재정의, PhysicsVolume Actor가 필요한 `physicsVolume_`, World에 구체 클래스가 없는 NavMovementComponent는 이 단계 시험이 없다(물리·Navigation 시험 묶음에서 — EI6c5e2 목록에 더한다).

### 32.68 EI6c5e2 — 남은 시험 묶음 1(개정 302)

2026-12-15 32.46절 남은 시험 중 엔진 쪽 변경 없이 닿는 것:

- **c5e2-D1 생성 끝 fault 격리:** 새 revision의 Awake가 fault를 내면 그 Actor의 `Finish`가 실패하고 World가 생성 실패처럼 새 Actor를 정리한다(파괴는 프레임 끝). 같은 묶음의 다른 Actor는 새 Actor로 이어진다. 보고는 재생성 1·잃은 수 1, Error 로그는 "was lost while it was regenerated"다. 잃은 Actor를 가리키던 참조는 참조 교체가 생성 끝 앞이라 정리된 새 Actor를 가리킨다(c5d2-D5). 다음 Tick 뒤 그 참조는 산 Actor가 아니다.
- **c5e2-D2 부모 부착 유지:** 다른 Actor의 component에 소켓·상대 위치로 붙은 Sparks Actor(실행 중 root)를 재생성하면 새 root가 같은 부모·소켓·상대 위치에 붙는다(c5c4-D2 실행 중 root 경로).
- **c5e2-D3 끝난 owner의 선언 subobject 읽기:** `ReadDeclaredSubobjects`는 끝난 owner에 StaleHandle이고 결과 칸을 건드리지 않는다.
- **남은 시험(다음 묶음):** 엔진 부분 VM 이동(두 단계 reload), 중첩 엔진 선언 subobject, 거부 경로(Sparks 아닌 root·목록 밖 subobject·부분 있는 되돌리기), owned component가 있는 공유 사슬, 부분 `$init` fault·값 되쓰기 실패, 할당 실패 표지 정리, 엔진 배치 변경 재생성, 종료 hook 이벤트 구독, 편집 데이터 없는 빌드 문구, c4a golden 오류, 물리(Constraint·Handle)·`physicsVolume_`·Navigation 재정의.
- **시험:** `ScriptWorld_RegenerationIsolatesAwakeFault`(Walker `Fragile` 필드 — 새 revision Awake가 Fragile이면 `Assert(false)`; Watcher Target이 Fragile Walker), `ScriptWorld_RegenerationKeepsParentAttachment`(holder root의 소켓 "Seat"·(0,0,5)에 붙은 Walker root — 재생성 1·부분 1, 새 root의 부모·소켓·상대 위치), `ReferenceSlot_ReadDeclaredSubobjects`에 끝난 owner.

### 32.69 EI6c5d4 — c5e1·c5d3 리뷰 반영(개정 303)

2026-12-15 리뷰(d39e3f979·96111c66c — must 없음, should 1·nit 4·누락 시험):

- **c5d4-D1 옮김 표 확인 비용:** c5d3-D3의 쌍마다 전체 확인이 `Restore`마다 돌아 c5d2-D4가 없앤 O(n²)가 돌아왔다. 처리기 계약을 정한다 — 한 묶음의 `Restore`들은 같은 pairs(같은 버퍼·내용)를 받는다. `Restore`는 버퍼·수와 되쓰는 객체 자신의 쌍만 확인한다(O(1) — 다르면 다시 만든다). `ReplaceHandles`는 runtime이 잃은 item을 빼고 다시 채운 목록을 받으므로 늘 다시 만든다(한 번 O(n)).
- **c5d4-D2 이동의 볼륨 추적 설정:** 편집 데이터 없는 빌드는 엔진 필드를 옮기지 않아(c5b-D1) 새 대상의 `shouldUpdatePhysicsVolume`이 클래스 기본값이 된다. 대상의 볼륨 추적은 MovementComponent의 설정(`componentShouldUpdatePhysicsVolume` — `SetUpdatedComponent`가 정한다)이므로 `RetargetForRegeneration`이 `autoRegisterPhysicsVolumeUpdates`일 때 다시 둔다. 볼륨 고르기는 새 대상의 시작 overlap 갱신이 한다(c5d3-D2의 "볼륨 추적 설정 없음"을 이것으로 정정 — 두 빌드가 같은 결과).
- **c5d4-D3 이벤트 인자 struct:** 안정 ID 있는 이벤트는 C++ 반사 이벤트뿐이다(컴파일러는 엔진 이벤트 심볼에만 ID를 싣고 Sparks 이벤트는 언어 이벤트다). 그래서 `IsEngineStruct` 경로의 struct lease는 C++ struct뿐이다. 주인이 Sparks 클래스인 안정 ID 이벤트는 계약 위반으로 거부한다(InvalidArgument — c5e1-D1의 장기 lease 조건을 지키는 문). 이 거부는 위조 bytecode로만 닿아 시험하지 않는다.
- **c5d4-D4 nit:** 끝난 자식 Warning은 "has ended or is being destroyed"다(살아 있지만 파괴 대기인 자식 — Destroyed — 도 같은 경로). `RemapRegeneratedHandles`는 시작부터 끝까지 옮기는 중 표지를 둔다(재정의 안의 다시 부르기·listener 더하기도 Busy).
- **시험:** `ActorRegeneration_LiveChildAttachFailureFails`(살아 있는 자식의 붙이기 거부 — 길이 0 회전 — 는 부모 되쓰기 InvalidArgument), `ActorRegeneration_NonSceneRuntimeRootPlacesClassRoot`(옛 실행 중 root가 ProjectileMovementComponent로 옮겨 가면 클래스 root가 root·옛 자리), `ActorRegeneration_MovementFollowsRegeneratedComponent`에 볼륨 추적 다시 두기(새 대상의 플래그를 끈 뒤 옮기기), `ScriptWorld_ShareRegenerationRollsBackWhenInnerRefuses`에 Pace가 옛 revision(Gait 없음). 잃은 item 뒤 `ReplaceHandles` 다시 만들기는 `Restore` 실패 주입이 처리기 안쪽에 닿지 않아 시험하지 않는다(늘 다시 만들어 구조로 막는다).

### 32.70 EI6c5e3 — 시험 묶음 2와 c5d4 리뷰 반영(개정 304)

2026-12-15 리뷰(d26ed27de·9efdd8bdf — must·should 없음, nit 3·누락 시험)와 32.68절 남은 시험:

- **c5e3-D1 부분 `$init` fault는 소스로 닿지 않는다:** 필드 초기값은 상수식이어야 한다(컴파일 오류 "A field's initial value must be a constant expression"). 따라서 부분 `$init`이 fault를 내는 경로는 위조 bytecode나 VM 실패뿐이다. "running the field initializers" 잃음 로그 경로는 남겨 두고 시험은 하지 않는다.
- **c5e3-D2 볼륨 추적 정정(c5d4-D2):** 편집 데이터 빌드는 엔진 필드 옮기기가 대상 값(게임이 바꿨으면 그 값)을 이어 쓴다. 이동 설정으로 덮으면 c5d3-D2("게임 상태를 바꾸지 않는다")와 어긋난다. 그래서 `RetargetForRegeneration`의 다시 두기는 편집 데이터 없는 빌드에서만 한다(엔진 필드가 오지 않아 이동 설정이 가장 가까운 값이다). 두 빌드의 결과가 다르다는 것은 c5b-D1(엔진 필드 옮기기는 편집 데이터 빌드만)의 결과다.
- **c5e3-D3 옮김 표 계약 단언:** 디버그 빌드(`ROCKS_BUILD_DEBUG`)는 `Restore` 캐시가 맞을 때도 쌍마다 확인해 같은 pairs 계약이 깨지면 단언으로 멈춘다(릴리스는 c5d4-D1의 O(1) 확인).
- **c5e3-D4 Sparks 주인 거부의 범위(c5d4-D3):** `IsScriptClass`는 이 host가 더한 모듈의 클래스만 본다. 다른 runtime이 등록한 Sparks 클래스(공유 사슬)는 그 클래스 스키마에 엔진 이벤트 연산(`EventOps`)이 없어 "the engine event has no runtime operations"로 거부된다. 타입 스키마에는 Sparks 소유 표지가 없어 그 이상은 판정하지 않는다.
- **시험:** `ScriptWorld_RegenerationMovesEnginePartReferences`(Grow 뒤 GrowMore 두 번째 재생성 — Watcher Target이 가리키던 엔진 부분 Lamp가 새 Rig의 새 Lamp로, 짝 부분 셋·더한 Bolt 기본값), `ScriptWorld_RegenerationKeepsAttachmentWhenParentRegenerates`(부모 Actor도 Walker — 재생성 2·부분 2, 새 root가 새 부모 root의 "Seat"·(0,0,5)), `ScriptWorld_RegenerationIsolatesAwakeFault`에 잃은 Actor를 owner로 가리키던 native Actor(다음 Tick 뒤 owner가 산 Actor가 아님), `ScriptEventBind_RefusesSparksOwner`(host에 Sparks 클래스로 더한 주인의 안정 ID 이벤트 InvalidArgument), `ActorRegeneration_MovementFollowsRegeneratedComponent`의 볼륨 추적을 게임이 끈 값으로(편집 데이터 빌드는 꺼짐 유지, 없는 빌드는 이동 설정).
- **남은 시험(다음 묶음):** 중첩 엔진 선언 subobject, 거부 경로(Sparks 아닌 root·목록 밖 subobject·부분 있는 되돌리기), owned component가 있는 공유 사슬, 부분 값 되쓰기 실패·할당 실패 표지 정리, 엔진 배치 변경 재생성, 종료 hook 이벤트 구독, 편집 데이터 없는 빌드 문구, c4a golden 오류, 물리(Constraint·Handle)·`physicsVolume_`·Navigation 재정의.

### 32.71 EI6c5e4 — 시험 묶음 3과 c5e3 리뷰 반영(개정 305)

2026-12-15 리뷰(ebf7d7852 — must·should 없음, nit 3·누락 시험)와 32.70절 남은 시험:

- **c5e4-D1 `$init` 잃음 경로 정정(c5e3-D1):** 필드 초기값은 상수식이지만 struct 값 생성(`var Last = Pace()`)과 선언 subobject 생성(`let Gear = Counter()`)은 `$init`에 든다. 따라서 그 fault 경로는 VM 실패(할당 포함)뿐이다. 이 잃음 로그는 "할당 실패 표지 정리" 묶음에서 함께 다룬다.
- **c5e4-D2 디버그 계약 단언 비용(c5e3-D3):** 쌍마다 확인을 `Restore`마다 하면 디버그 빌드에서 O(n²)이다. 표를 만든 뒤 첫 재사용에서 한 번만 확인한다(표 하나에 O(n) — 다시 만들거나 Reset하면 다시 확인한다).
- **c5e4-D3 공유 사슬의 소유 component:** 공유 요청 재생성은 각 runtime이 자기 World의 Actor와 그 선언 subobject 부분을 함께 다시 만든다(부분 짝·값 이동은 runtime마다). 안쪽 runtime 거부의 되돌리기도 부분까지 옛 revision으로 다시 만들어 값을 잇는다(c4c 되돌리기 + c5 부분 경로). 코드 변경은 없고 시험으로 확인한다.
- **c5e4-D4 Engine Components 재정의 접수:** Gameplay·Ai·Navigation의 `RemapRegenerationHandles` 재정의와 GameInstance의 LocalPlayer listener가 들어왔다(EngineRuntime 41장, 6bceadb9b — ERD137–ERD139). c5d2-D1 setter 경로 예외는 PathFollowing actorHit 구독, CMC 접촉 구독·movementBase Tick 간선이고, BehaviorTree 실행 중 blackboard 재생성은 관찰자를 잃는다는 Warning이다. c5d2-D3 목록의 LocalPlayer 항목이 이로써 끝났다.
- **시험:** `ScriptWorld_ShareRegeneration*`에 Sparks component `Counter`와 Walker `let Gear`(성공 — 두 World 부분 짝 2·main Gear 값 42 이동·side 기본값; 거부 되돌리기 — 다시 만든 Walker의 새 Gear 값 42), `ScriptWorld_RegenerationMovesEnginePartReferences`에 Lamp를 갱신 대상으로 둔 ProjectileMovementComponent(새 Lamp로), `ScriptWorld_RegenerationKeepsAttachmentWhenParentRegenerates`를 두 만든 순서(부모 먼저·자식 먼저)로, 새 부모 root의 옛 자리 (10,0,0), `ScriptEventBind_RefusesSparksOwner`에 대조(Sparks 클래스로 더하기 전에는 묶이고, 더한 뒤 같은 요청은 묶음 재사용보다 먼저 거부), `ActorRegeneration_MovementFollowsRegeneratedComponent`를 반대 구성으로(이동 설정 꺼짐·게임이 대상 추적을 켬 — 편집 데이터 빌드는 켜짐 이동, 없는 빌드는 꺼짐).
- **남은 시험(다음 묶음):** 중첩 엔진 선언 subobject, 거부 경로(Sparks 아닌 root·목록 밖 subobject — 지금 API로 만들 수 있는지 확인), 부분 값 되쓰기 실패·할당 실패 표지 정리(`$init` 잃음 포함), 엔진 배치 변경 재생성, 종료 hook 이벤트 구독, 편집 데이터 없는 빌드 문구, c4a golden 오류, 물리(Constraint·Handle)·`physicsVolume_`·Navigation 재정의.

### 32.72 EI6c5e5 — 종료 hook 이벤트 연결 시험, c5e4 리뷰 반영, 남은 시험 정리(개정 306)

2026-12-15 리뷰(c9d0e03b2 — must·should 없음, nit 2·누락 시험)와 32.71절 남은 시험:

- **c5e5-D1 종료 hook의 이벤트 연결:** 재생성의 종료 hook(Disable)이 `on Source.X` 원천 필드를 다른 발행자로 바꿔도 끝난 instance의 연결은 Detach와 함께 지워진다(남는 엔진 구독 없음). 새 객체는 종료 앞에 보관한 원천 값으로 생성 끝에 다시 연결한다. 코드 변경은 없고 시험으로 확인한다.
- **c5e5-D2 디버그 계약 단언 범위(c5e4-D2 보강):** 표를 만든 뒤 첫 재사용에서 한 번만 쌍마다 확인하므로 1번째와 2번째 `Restore` 사이의 변경만 잡는다. 그 뒤로는 probe 한 쌍만 본다. 이 단언을 근거로 계약(같은 pairs)을 넓히지 않는다.
- **c5e5-D3 시험 구성:** 볼륨 추적 시험은 빌드마다 새 대상 기본값(꺼짐)과 다른 값을 쓴다. 편집 데이터 빌드는 게임이 켠 대상 값을 옮기고, 없는 빌드는 이동 설정 켜짐을 다시 둔다. 엔진 부분 Lamp를 갱신 대상으로 둔 이동은 새 Lamp의 `physicsVolumeChanged` 구독과 다음 Tick 뒤 유지까지 본다.
- **c5e5-D4 남은 시험 정리(EI6c5 시험 묶음 끝):** 지금 닿지 않거나 다른 단계의 기반이 필요한 항목은 그 단계로 넘긴다.
  - 중첩 엔진 선언 subobject: 선언 subobject를 가진 엔진 component 클래스가 아직 없다. 그런 클래스가 생기면(엔진 component 카탈로그) 시험한다.
  - 거부 경로(Sparks 아닌 소유자·목록 밖 subobject): 공개 API로는 만들 수 없다(ClassSubobject origin은 클래스 생성만 주고 선언 필드는 ReadOnly다). 방어 경로로 두고 문구만 유지한다.
  - 부분 값 되쓰기 실패·할당 실패 표지 정리(`$init` 잃음 포함): runtime 안쪽까지 닿는 실패 주입이 필요하다. VM 실패 주입 기반이 생기면 한 묶음으로 한다.
  - 엔진 배치 변경 재생성: 실행 중에는 엔진 C++ 타입이 바뀌지 않는다(바뀌면 "Tryout 재시작" — EI6f). 시험용 엔진 schema revision 등록 경로가 생기면 한다.
  - 편집 데이터 없는 빌드 문구: 그 구성의 시험 빌드가 없다(빌드 구성이 생길 때).
  - c4a golden 오류·물리(Constraint·Handle)·`physicsVolume_`·Navigation 재정의: 물리 장면·PhysicsVolume·Navigation 시험 기반이 있는 각 모듈 시험 묶음에서 한다(Engine Components가 Gameplay·Ai·Navigation 재정의 시험을 이미 더했다 — c5e4-D4).
- **시험:** `ScriptWorld_RegenerationEndingHookRewiresNoStaleEvent`(새 파일 ScriptWorldEventRegenerationTests — Disable이 Source를 far로 바꿔도 재생성 뒤 구독 1·Source는 near, far 발행은 받지 않고 near 발행은 새 Listener가 받음, Total 3→7), `ActorRegeneration_MovementFollowsRegeneratedComponent` 빌드별 구성, `ScriptWorld_RegenerationMovesEnginePartReferences`에 새 Lamp 구독·다음 Tick 뒤 유지.

### 32.73 EI6c6 상세 — 편집 World 배치 instance(개정 307)

2026-12-15 코드 확인(c-D6 EI6c6 — 편집 World 배치 instance·Prefab override 고아 보존·편집기 undo·선택). 지금 재생성 경로는 편집 World Actor를 게임 World처럼 다루는데, 배치 instance에 대해 다음 넷을 잃는다:

1. **Level 목록과 자리:** 새 Actor는 늘 Level `actors_` 끝에 붙는다. 편집 World의 `actors_` 순서는 저장 값이라(LevelPackage 6.2절 — 삭제는 순서를 지켜 뗀다) 재생성 뒤 저장 byte가 바뀐다. prefab 펼친 Actor(`spawnedActors_` — AdoptActors Spawned)는 `actors_`로 옮겨져 배치 Actor로 저장된다.
2. **외부 장부 칸(`ledgerEntry`·`ledgerInstance`):** 옛 Actor 레코드를 지울 때 장부 release(`PrefabWorld::OnRelease`)가 돌아 원형 사용 수·추적 인스턴스 `liveActors`가 줄고 0이면 인스턴스 항목이 사라진다. 새 Actor는 칸이 없다.
3. **앵커:** 추적 인스턴스 최상위 root의 앵커(과 앵커 frame — Prefab 14.6절·15.27절)는 World component 표에 있어 root가 새 객체가 되면 사라진다(인스턴스 원점이 풀린다).
4. **Prefab 장부의 handle:** `PrefabInstanceRecord`의 `nodes`·`added`·`actors`·`attachParent`는 World 장부 밖 handle이라 옛 객체를 가리킨다(`FindPrefabNode`가 StaleHandle).

결정:

- **c6-D1 목록·자리 보존(World):** `ActorRegenerationRecord`에 `spawnedList`·`levelPosition`을 담는다. `SpawnActorForRegeneration`은 같은 목록에 넣고, 편집 World의 `actors_`면 옛 자리에 끼운다(종료가 순서를 지켜 뗐으므로 옛 index — 뒤 원소 위치를 고친다, 길이를 넘으면 끝). 게임 World와 `spawnedActors_`는 끝에 붙인다(순서가 저장 값이 아니다 — Prefab 12.2절). 같은 Level에서 여럿을 재생성하면 옛 자리 오름차순으로 끼워야 원래 순서가 되므로 처리기(ScriptWorldRegeneration)는 Spawn을 그 순서로 부르지 않아도 되게 World가 끼울 때 "아직 비어 있는 옛 자리"를 기준으로 한다 — 단순히: 묶음의 Actor Spawn은 runtime item 순서이고, World는 각 Actor를 `min(levelPosition, 길이)`에 끼운다. 오름차순이 아닌 순서로 끼우면 순서가 어긋날 수 있으므로 처리기 `Spawn`이 아니라 World `EndActorsForRegeneration`이 지운 자리를 기록하고 `SpawnActorForRegeneration`이 그 기록으로 끼울 자리를 다시 셈한다(c6a 구현에서 정한다 — 시험: 한 Level의 둘을 역순으로 재생성해도 순서 유지).
- **c6-D2 장부 칸 넘기기(World):** 재생성 종료(`EndActorsForRegeneration`·`EndForRegeneration`)는 장부 release를 부르지 않고 칸 둘을 기록(`ledgerEntry`·`ledgerInstance`)으로 옮긴다(계수는 그대로 — 같은 Actor가 이어진다). `SpawnActorForRegeneration`은 기록의 칸을 새 레코드에 두고 기록의 칸을 0으로 한다(칸은 늘 한 곳에만 있다). 새 Actor를 만들지 못하면(Spawn 실패·잃음 전 Reset) 처리기가 `World::ReleaseRegenerationLedger(record)`로 release를 한 번 부른다(칸이 0이면 아무것도 하지 않는다). 새 Actor를 만든 뒤 잃으면(Discard·생성 끝 실패 정리) 새 레코드의 칸으로 보통 release가 돈다. 되돌리기(옛 revision으로 다시 만들기)도 같은 경로다.
- **c6-D3 앵커 보존(World):** Actor 기록은 옛 root의 앵커·frame을, component 기록은 자기 앵커·frame을 담는다(없으면 없음). Actor 되쓰기는 root를 옛 자리에 둘 때(`rootElsewhere`가 아닐 때) 새 root에 앵커를 다시 두고, component 되쓰기는 자기 앵커를 다시 둔다(부착 복원 뒤 — `AttachTo`가 앵커를 지우므로). 앵커 두기 실패는 Warning이다(그 객체를 잃지 않는다 — 인스턴스 원점만 풀린다).
- **c6-D4 Prefab 장부 handle(Prefab):** `PrefabWorld`는 World에 장부를 묶을 때(`BindActorLedger`) 재생성 handle listener(c5d2-D3)를 더하고 풀 때 지운다. listener는 모든 인스턴스 항목의 `nodes`·`added[].handle`·`actors`·`attachParent`를 옮긴다. 옮겨지지 않았는데 끝난 객체(짝 없는 선언 subobject — 새 revision이 지운 `let`)는 null로 둔다(만들지 않은 노드와 같다 — `FindPrefabNode` NotFound). 그 노드를 가리키던 override 항목은 `unapplied`에 더하고 `PrefabOverrideOrphaned` Warning을 낸다(수집이 옛 주소 그대로 다음 집합에 옮긴다 — PF7a1b, 고아 보존). 새 revision이 더한 선언 subobject는 원형 노드가 아니라 클래스 기본 subobject다(원형을 다시 해석할 때 PF7 전파가 다룬다).
- **c6-D5 편집기 undo·선택(EI6f):** 편집기 거래 기록·선택 집합은 Strata 쪽 handle이라 EI6f가 옮긴다. 이 단계는 그 입력을 준다: `ScriptSessionReload`에 이번 reload의 재생성 쌍(옛→새, Actor·component·선언 부분)을 담는다(관찰자가 읽는다 — c6c). UE도 BP 재컴파일의 재인스턴스 뒤 편집기 선택을 새 객체로 바꾸고 거래 버퍼의 참조를 옮긴다.
- **c6-D6 나눔:** c6a — World(목록·자리, 장부 칸, 앵커, `ReleaseRegenerationLedger`)와 ScriptWorld 처리기의 잃음 경로. c6b — Prefab listener·고아 보존. c6c — 재생성 쌍 보고(EI6f 입력).
- **시험:** c6a — 편집 World 한 Level 배치 Actor 셋 중 가운데 재생성 뒤 순서 유지·둘 역순 재생성, spawned 목록 Actor가 그 목록에 남음, 장부 칸 같음·release 없음(계수 fixture), Spawn 실패 시 release 한 번, 앵커·frame 유지. c6b — 추적 인스턴스의 Sparks Actor 재생성 뒤 `liveActors` 그대로·`FindPrefabNode`가 새 객체, 지운 `let` 노드 NotFound와 그 override의 `unapplied`·Warning, listener 풀기. c6c — 관찰자가 쌍을 읽음.

### 32.74 EI6c5e6 — 할당 실패 전수, 부분 값 잃음 수, c5e5 리뷰 반영(개정 308)

2026-12-15 리뷰(ee444feb0 — must 없음, should 1·nit 2·누락 시험)를 반영한다. should는 32.72절 c5e5-D4의 미룸 사유 하나가 틀렸다는 것이다: 할당 실패 주입은 이미 있다(`test::NFailAllocator` — ScriptRuntime `ScriptReload_AllocationFailures`가 쓴다). 그래서 할당 실패 표지 정리를 지금 한다. 할당 아닌 VM fault 주입만 미룬다.

- **c5e6-D1 할당 실패 전수:** ScriptWorld 재생성 fixture가 session을 다른 allocator로 다시 열 수 있게 한다(`Restart` — 컴파일은 한 번). runtime·VM·재생성 처리기 할당이 모두 그 allocator를 쓴다. 시험은 소유 component를 더하는(Grow) R3 reload와 지우는(Shrink) R3 reload의 n번째 할당을 실패시킨다. 시도마다 다음을 본다.
  - 결과는 성공이거나 OutOfMemory 거부다.
  - 거부면 Rig이 옛 Rig 그대로이거나, 옛 revision으로 다시 만든 Rig이다(종료 뒤 거부 — c4b-D6). 어느 쪽이든 Hits 4·Gear 42가 그대로이고, 같은 reload를 다시 하면 재생성한다.
  - 성공이면 재생성했거나, 잃은 객체를 수와 로그로 알린다.
  - 어느 쪽이든 재생성 표지가 남지 않고 다음 Tick이 정상이다.
  - 상한 안에서 실패가 닿지 않는 시도에 이른다.

  표지 확인은 새 진단 `ScriptRuntime::RegenerationMarkers()`가 한다. 이 값은 `regenerating` 표지가 선 instance 수와 `captureDeferred` 클래스 기록 수의 합이다. 처음 돌린 결과는 Grow 340여 번, Shrink 320여 번 시도이고 거부 630여 번이다. World allocator의 할당 실패(Spawn·기록·handle 표)는 World 재생성 기록을 바꾸는 c6a에서 `ActorRegeneration` 전수로 한다.
- **c5e6-D2 부분 값 잃음 수(버그):** 전수 시험이 조용한 손실을 찾았다. 선언 subobject(부분)의 값 되쓰기가 실패하면(새 instance 찾기·`$init`·`RestoreInstanceValues`) 원인 로그만 남고, 보고의 `regenerationValues.lost`가 늘지 않았다. 그래서 reload가 성공으로 보이면서 Gear 값이 기본값이 됐다. 이제 그 부분이 보관한 필드 수를 잃은 값으로 센다. 복원이 중간에 실패해 앞서 쓴 칸이 남아도, 무엇을 썼는지 보장하지 않으므로 모두 잃은 수로 센다. 뿌리 객체의 되쓰기 실패는 지금처럼 그 객체를 잃는다(`regenerationLost`).
- **c5e6-D3 c5e5-D4 미룸 사유 정정:**
  - 부분 값 되쓰기 실패·할당 실패 표지 정리(`$init` 잃음의 할당 경로 포함)는 c5e6-D1로 끝났다. 할당 아닌 VM fault 주입(`$init` 스크립트 fault)만 VM 실패 주입 기반이 생길 때로 남는다(c5e4-D1 — 필드 초기값은 상수식이다).
  - 중첩 엔진 선언 subobject는 엔진 component 클래스가 없어서만 막힌 것이 아니라 World가 막는다. `CreateDeclaredSubobjects`(WorldActors.cpp)는 `SpawnActor`에서 Actor 클래스의 선언만 만들고 component의 선언 subobject로 재귀하지 않는다. 풀리는 조건은 "World가 component의 선언 subobject를 만들 때"다.
  - 편집 데이터 없는 빌드: 시험 대상 가운데 `ROCKS_WITH_EDITOR_DATA=0` 구성이 없어 `ActorRegeneration_MovementFollowsRegeneratedComponent`의 `#if !ROCKS_WITH_EDITOR_DATA` 갈래는 컴파일되지 않는다. 그 구성의 시험 target이 생기면 돈다(선례: Foundation.Target.cs FoundationModular처럼 구성별 target).
- **c5e6-D4 시험 강화:**
  - 종료 hook이 돈 것을 보인다. 두 revision에서 같은 Sparks 클래스 Tally를 두고, Listener의 Disable이 `Counter.Bump()`로 Count를 올린다. Sparks는 다른 객체 필드를 직접 쓰지 못하므로 메서드를 부른다. reload 뒤 Count는 1이고 다음 Tick 뒤에도 1이다.
  - 구독 수는 reload 직후(재생성 Tick 안)부터 1이다.
  - 엔진 부분 Lamp의 볼륨 구독은 "하나 이상"(`IsBound`)이 아니라 정확히 하나다. 이를 위해 Core `Event::BoundCount()`(호출될 native 구독과 리플렉션 바인딩 수 — delegate Stats의 bound)를 더한다. 재생성 직후와 다음 Tick 뒤 모두 1이다.
- **시험:**
  - `ScriptWorld_RegenerationAllocationFailures`: Grow·Shrink 전수. Grow에는 부분 값만 잃는 시도가 있어 그 경로를 밟는다.
  - `ScriptWorld_RegenerationEndingHookRewiresNoStaleEvent`: Tally Count 1, reload 직후 구독 1.
  - `ScriptWorld_RegenerationMovesEnginePartReferences`: `BoundCount` 1, 다음 Tick 뒤 1.

### 32.75 EI6c6a 구현 상세 — World 재생성 자리(개정 309)

2026-12-15 코드 확인으로 32.73절 c6-D1·D2를 구체화하고 하나를 더한다:

- **c6a-D1 출처 보존(c6-D1 보강):** 지금 `SpawnActorForRegeneration`은 `SpawnActorDeferred`라 게임 World에서는 늘 Runtime 출처로 `spawnedActors_`에 넣는다. 그래서 게임 World의 배치 Actor(`actors_` — 레벨에서 읽은 Default·PrefabNode·InstanceAdded 출처)가 재생성되면 실행 중 생성 Actor로 바뀐다(저장·스트리밍 판정이 달라진다). 편집 World에서도 prefab 노드 Actor(PrefabNode)가 Default 출처가 된다. 새 Actor는 옛 Actor의 출처와 목록을 그대로 받는다(선언 subobject는 지금처럼 ClassSubobject). UE도 재인스턴스한 Actor는 옛 Actor의 레벨·플래그를 잇는다.
- **c6a-D2 World가 쥐는 재생성 자리(c6-D1·D2 구체화):** 목록·자리·출처·장부 칸은 기록(Capture — 읽기만)이 아니라 World가 재생성 끝내기에서 Entity Guid별 "재생성 자리"로 쥔다. 기록 API와 End API는 바뀌지 않는다.
  - **End:** `EndActorsForRegeneration`·`EndForRegeneration`의 Actor 끝내기는 하나도 끝내기 전에 Actor마다 자리를 만든다: Entity Guid, Level, 옛 handle, 목록(`spawnedList`), 끝내기 전 자리(`levelPosition` — 묶음의 어느 Actor도 아직 빠지지 않은 번호), 출처, 장부 칸 둘. 장부 칸은 Actor 레코드에서 자리로 옮긴다(레코드 삭제가 release를 부르지 않는다 — 같은 Actor가 이어진다). 자리 용량은 검사 뒤·끝내기 전에 확보한다(할당 실패면 아무것도 끝내지 않은 OutOfMemory).
  - **Spawn:** `SpawnActorForRegeneration`은 record의 Entity Guid로 자리를 찾아 같은 목록·출처로 만든다. 편집 World `actors_`면 `원래 자리 − (같은 Level에서 아직 채우지 않은 앞 자리 수)`(길이를 넘으면 끝)에 끼운다. 그래서 어떤 순서로 만들어도, 잃은 Actor가 있어도 남은 Actor의 상대 순서가 원래와 같다. 게임 World와 `spawnedActors_`는 끝에 붙인다. 장부 칸은 새 레코드로 옮기고 자리를 채움으로 둔다. 자리가 없으면(재생성 끝내기로 끝내지 않은 Entity) InvalidArgument다(옛 Actor가 살아 있으면 지금처럼 AlreadyExists가 먼저다).
  - **묶음 끝:** 새 `World::ReleaseRegenerationSlot(oldActor)`는 옛 Actor 하나의 자리를 지운다. 채우지 않은 자리(Spawn 실패·만들기 전 잃음)면 장부 칸을 옛 handle로 release한다. 처리기 `Reset`이 기록한 Actor마다 부른다(묶음마다 — 성공·거부 모두). Actor 단위인 것은 공유 reload 사슬처럼 여러 묶음이 한 World에서 겹쳐도 다른 묶음의 자리를 건드리지 않게 하려는 것이다. 만든 뒤 잃은 새 Actor(Discard·생성 끝 실패)는 새 레코드의 칸으로 보통 release가 돈다. 재생성 끝내기가 같은 Entity의 놓지 않은 자리(채웠든 아니든)를 보면 앞 묶음이 놓지 않은 것이라 계약 위반이다. Error 로그 뒤 그 자리를 같은 방법으로 정리하고 새로 만든다. `UnbindActorLedger`는 자리의 장부 칸도 0으로 한다.
- **c6a-D3 앵커(c6-D3 그대로):** Actor 기록은 옛 root의 앵커·frame을, component 기록은 자기 앵커·frame을 담는다(`anchored`·`anchor`·`anchorFrame`). 되쓰기는 부착 복원 뒤(`AttachTo`가 앵커를 지운다) frame과 함께 둔다. 실패는 Warning이다. 기록 헤더가 frame 타입을 쓰도록 `ComponentAnchorFrame`을 자기 헤더(`World/ComponentAnchorFrame.h`)로 옮긴다(World.h가 포함 — 쓰는 쪽 변경 없음).
- **c6a-D4 World allocator 할당 실패 전수:** `ActorRegeneration` 전수 시험을 더한다(32.74절 c5e6-D1에서 넘김). 편집 World에서 장부 칸이 있는 배치 Actor 셋의 가운데를 Capture → End → Spawn → Restore → Finish로 재생성한다. n번째 World 할당이 실패하면 각 단계는 그 오류이고, 실패 뒤 `ReleaseRegenerationSlot`으로 정리하면 장부 계수가 맞는다(release 한 번, 또는 새 Actor가 칸을 가짐). 상한 안에서 실패가 닿지 않는 시도에 이른다.
- **c6a-D5 component 이름·출처(리뷰 nit 8 — 저장 byte):** 편집 World의 component 이름(`<타입>_<n>`)은 저장 값이고 prefab override 경로가 쓴다. 지금 실행 중 부분·단독 재생성 component는 새 Actor·같은 Actor의 이름 계수로 새 이름을 받는다(번호가 빈 자리면 이름이 바뀐다). 또 출처(InstanceAdded 등)를 잃는다. 기록이 옛 이름과 출처를 담고, `AddComponentForRegeneration`이 그 이름·출처로 만든다. 단독 재생성은 같은 Actor 아래라 옛 component가 이름을 쥐고 있다. 그래서 재생성 끝내기가 끝낸 component 부분 트리의 이름을 놓는다(`DiscardOwnedNames` — 회수 전에 새 객체가 이름을 쓴다). 이름이 이미 다른 객체에 있으면 지금처럼 새 이름이고 Warning이다. Actor 자체는 이름 없이 만든다(Entity Guid가 정체다).
- **c6a-D6 실행 중 부분 다시 만들기 실패의 값(리뷰 should 1 — 32.74절 c5e6-D2와 같은 조용한 손실):** `CarryRegenerationParts`가 새 부분이 없으면 늘 버림(dropped)으로 셌다. 그런데 실행 중 부분(`runtime`)은 처리기가 늘 다시 만들므로 없으면 실패다. 선언 부분은 부모 부분을 실패로 잃었으면 실패다. 실패면 보관 필드 수를 `values.lost`에 더하고 원인 로그를 남기며, 새 보고 칸 `regenerationLostParts`로 센다. 의도한 버림(새 revision이 지운 `let`·바뀐 타입)만 `regenerationDroppedParts`다.
- **c6a-D7 나눔:** c6a1 — 재생성 자리(목록·자리·출처·장부 칸, `ReleaseRegenerationSlot`)와 c6a-D6. c6a2 — 앵커(c6a-D3)와 component 이름·출처(c6a-D5). c6a3 — World allocator 전수(c6a-D4).
- **c6b·c6c 보강(리뷰 nit 5–7):**
  - c6b listener가 override를 `unapplied`에 더하다 할당이 실패하면, Error 로그 뒤 그 인스턴스를 "수집 금지"로 표시한다. 수집은 그 인스턴스에 실패를 돌려주고, 고아 override를 조용히 잃지 않는다. "끝난 객체"는 listener 안에서 remap이 옛 handle 그대로를 돌려주고 World 장부에 없는(`With` StaleHandle) 객체다.
  - Actor 전체를 잃으면 장부 release가 그 Actor를 인스턴스에서 뺀다(`liveActors` 감소). 그 Actor의 노드를 가리키던 override도 같은 고아 보존 규칙을 따른다(`unapplied`·Warning).
  - c6c 보고는 쌍과 함께 "짝 없이 끝난 객체"(잃은 Actor·버리거나 잃은 부분) 목록을 준다. EI6f가 선택·거래에서 그 객체를 뺀다.
- **시험:**
  - c6a1:
    - 편집 World 한 Level 배치 Actor 다섯 중 이웃한 둘과 떨어진 둘을 역순으로 재생성해도 순서가 유지된다.
    - 잃은 Actor가 있어도 남은 Actor의 순서가 유지된다.
    - spawned 목록 Actor는 그 목록에 남는다.
    - 게임 World 배치 Actor는 `actors_`·옛 출처를 유지하고, 편집 World PrefabNode·InstanceAdded·Default 출처도 유지한다.
    - 장부 칸이 같고 release가 없다(계수 fixture). Spawn 실패면 `ReleaseRegenerationSlot`이 release를 한 번 한다.
    - 자리 없는 Spawn은 InvalidArgument다. 놓지 않은 같은 Entity 자리는 다음 End가 Error 로그 뒤 정리한다. `UnbindActorLedger` 뒤에는 release가 없다.
  - c6a2: 앵커·frame 유지, 실행 중 부분·단독 component의 이름·출처 유지.
  - c6a3: c6a-D4 전수. 실행 중 부분이 있는 Actor도 넣어, 부분 다시 만들기 실패면 `regenerationLostParts`·`values.lost`가 는다(c6a-D6 — 실패를 일으킬 길이 World 할당 실패뿐이다).

### 32.76 EI6c6a2 — 앵커·component 이름·출처, c6a1 리뷰 반영(개정 310)

2026-12-15 c6a2 구현과 b401582a4(c6a1) 리뷰(must 없음, should 2, nit 3)를 함께 정한다:

- **c6a2-D1 앵커(c6a-D3 구현):** Actor 기록은 옛 root의 앵커를 `rootAnchored`·`rootAnchor`·`rootAnchorFrame`에, component 기록은 자기 앵커를 `anchored`·`anchor`·`anchorFrame`에 담는다. Actor 되쓰기는 새 root의 부착 복원 뒤에, component 되쓰기는 마지막(부착·자식 복원 뒤)에 `SetComponentAnchor(component, anchor, frame)`로 둔다. 되쓰기는 새 객체가 Constructed(등록 전)일 때라 시작한 게임 World의 Static·Stationary component도 이동 검사(UE `CheckStaticMobilityAndWarn`과 같은 등록 뒤 검사)에 걸리지 않는다. 실패는 Warning이고 객체는 잃지 않는다(추적 인스턴스 원점만 풀린다).
- **c6a2-D2 이름·출처(c6a-D5 구현):** component 기록이 옛 이름(`name`)과 출처(`origin`)를 담는다. `AddComponentForRegeneration`은 기록을 내부 `AddComponentAt`에 넘겨 그 이름(이미 다른 객체에 있으면 Warning 뒤 새 이름)과 출처(기록이 없으면 지금처럼 Runtime·Default)로 만든다. 재생성 끝내기는 끝낸 component 부분 트리의 이름을 바로 놓는다(`DiscardOwnedNames`).
- **c6a2-D3 겹친 묶음의 자리 번호(리뷰 should 1·2):** 32.75절 c6a-D2의 끼울 번호 식은 모든 자리가 같은 기준 목록의 번호라고 가정한다. 그런데 뒤 묶음의 End는 앞 묶음 Actor가 이미 빠진 목록에서 번호를 읽는다. 예: [A0,A1,B2,X3]에서 묶음 A가 A1, 묶음 B가 B2를 끝내면 둘 다 번호 1이다. 그래서 B'이 A1' 앞에 끼일 수 있다. 처리기 경로에 끼어드는 묶음이 지금 없어도 Actor 단위 놓기가 겹침을 허용하므로 정규화한다.
  - End가 자리를 만들 때 지금 번호 p를 표의 기준 목록(표를 시작할 때의 목록) 번호로 바꾼다. 앞 묶음들의 채우지 않은 같은 Level `actors_` 자리(끝냈고 아직 만들지 않았거나 잃은 Actor)가 빠진 Actor다.
  - 기준 번호 o는 `o = p + #(빠진 자리 중 번호 ≤ o)`를 만족하는 가장 작은 값이다(빠진 자리마다 뒤를 한 칸 민다 — 고정점 반복). 채운 자리의 Actor는 목록에 다시 있으므로 빼지 않는다.
  - 끼울 번호 식은 그대로다. 위 예에서 B 자리는 2가 되어 어느 순서로 만들어도 [A0,A1',B',X3]이다.
  - 다른 Entity의 자리가 새도(채우지도 놓지도 않음) 그 자리를 빠진 Actor로 양쪽 식이 같이 세므로 순서가 어긋나지 않는다. 표가 비지 않을 뿐이고 Shutdown이 놓는다(c6a2-D4).
  - 한계: 묶음 사이에 다른 경로가 같은 Level에 Actor를 더하거나 빼면 기준이 흔들린다. 재생성 묶음은 한 엔진 단계 안에서 끝나므로 지금 경로에는 없다.
- **c6a2-D4 Shutdown의 열린 자리(리뷰 nit 3):** `World::Shutdown`은 Actor 정리 전에 놓지 않은 자리를 Error 로그 뒤 놓고(채우지 않았으면 장부 release 한 번) 표를 비운다. 그 뒤 처리기 `Reset`(EndWorld의 `SetWorld(nullptr)`)의 놓기는 자리가 없어 아무것도 하지 않는다. 장부 통지가 Shutdown 안에서 끝난다.
- **c6a2-D5 문구(리뷰 nit 4·5):** 32.75절 stale 검사 문구를 "놓지 않은 자리"로 맞춘다(채운 자리도 잡는다 — 동작은 그대로). 채우지 않고 놓은 자리가 표를 비울 때까지 계산에 남는 근거(그 Actor가 영구히 빠졌다)를 코드 주석에 적는다.
- **c6a2-D6 선언 subobject 단독 재생성의 출처(구현 중 발견):** 소유 Actor가 남고 선언 subobject component 하나만 재생성되면(예: Character의 이동 component) 옛 출처는 ClassSubobject다. 그런데 Core `ConstructionContext::SetCreationOrigin`은 ClassSubobject를 거부한다(선언 생성 경로만 정한다 — Prefab 16.31절 E2). 그래서 이 재생성이 실패했다. 새 component는 되쓰기로 같은 선언 칸에 들어가는 그 선언 부분이다(UE도 재인스턴스한 기본 subobject가 `RF_DefaultSubObject`를 잇는다). Runtime·Default로 바꾸면 저장·수집이 같은 이름의 추가 component로 본다. 그래서 재생성 전용 `ConstructionContext::SetRegenerationOrigin(origin)`을 더한다. ClassSubobject도 받고, 그 밖은 `SetCreationOrigin`과 같다. `AddComponentAt`이 기록이 있을 때 이것을 쓴다.
- **시험(c6a2):**
  - 겹친 묶음 둘(앞 묶음 자리가 열린 채 다음 묶음 End)을 두 순서로 만들어도 원래 순서다. 다른 Entity의 새는 자리가 있어도 다음 묶음이 원래 자리에 끼고, Shutdown이 그 자리를 놓는다.
  - 편집 World에서 `spawnedActors` Actor와 `actors` Actor를 한 묶음으로, `actors` 쪽을 먼저 만들어도 순서와 목록이 맞다.
  - 열린 자리가 있는 채로 Shutdown하면 장부 release가 한 번이고, 그 뒤 놓기는 아무것도 하지 않는다.
  - 단독 component 재생성: 둘째 component만 재생성해도 이름이 같고(번호 사이가 빈다), root도 이름·출처·앵커·frame을 잇는다. 시작한 게임 World의 Static root다.
  - Actor 재생성: 선언 root(SubobjectActor)의 앵커·frame을 잇는다.
  - 선언 subobject 단독 재생성(기존 `RegenerationHandles_MovementComponentRelinksController`)이 ClassSubobject 출처로 성공한다.
- **c6a3에 더함(리뷰 빠진 시험):** 처리기 경로(ScriptWorld 수준)에서 reload가 End 뒤 거부되거나 Spawn이 실패할 때, `Reset`이 자리를 놓고 장부 계수가 맞는다.

### 32.77 EI6c6a3 — World 할당 실패 전수, 버린 새 Actor의 자리(개정 311)

2026-12-15 c6a3 시험을 쓰며 처리기 버리기 경로의 버그 하나를 찾았고, 32.75절 c6a-D4 시험 구성을 World 규칙에 맞게 고친다. 7926a87fb(c6a2) 리뷰(must 없음, should 1, nit 3)도 함께 반영한다:

- **c6a3-D1 버린 새 Actor의 자리(버그):** 처리기 `Discard`는 되쓰기·참조 교체에 실패한 새 Actor(Constructed)를 `EndActorsForRegeneration`으로 끝낸다. 그런데 재생성 끝내기는 이 Actor에도 자리를 만들었다.
  - 같은 Entity의 채운 자리(옛 Actor 자리)를 "앞 묶음이 놓지 않은 자리"로 보고 Error 로그 뒤 놓았다. 계약 위반이 아닌데 Error가 났다.
  - 새 자리는 새 Actor handle을 쥔다. 그런데 처리기 `Reset`은 옛 handle로만 놓으므로 그 자리가 Shutdown까지 열려 있었다(Shutdown이 Error 뒤 놓는다). 장부 칸도 그 자리로 옮겨져 release가 Shutdown까지 늦었다.
  - 이제 재생성 끝내기는 Constructed Actor에 자리를 만들지 않는다. Constructed Actor는 기록할 수 없으므로(Capture는 FinishSpawning 전이면 InvalidArgument) 다시 만들 대상이 아니다. 재생성이 만든 뒤 버리는 Actor이거나 지연 생성한 Actor다. 장부 칸은 레코드에 남고, 레코드 삭제가 보통처럼 release를 한 번 부른다(32.75절 c6a-D2의 "만든 뒤 잃은 새 Actor는 새 레코드의 칸으로 보통 release" 그대로).
  - 같은 Entity의 채운 자리가 열려 있으면 Error 없이 "채우지 않음"으로 되돌린다. 그 Actor가 목록에서 다시 빠졌으므로, 같은 묶음의 뒤 Spawn 끼울 번호와 다른 묶음의 기준 번호가 빠진 자리로 센다. 장부 칸은 이미 새 레코드로 옮겼으므로 자리는 칸이 없다(놓을 때 release 없음).
  - 일반화(리뷰 nit 2): 열린 자리를 채운 새 Actor의 레코드가 지워지면(버림·생성 끝 실패 정리) 그 자리를 채우지 않음으로 되돌린다. 예: [X0,A1,B2,Y3]에서 묶음 1이 A'을 채운 뒤 잃으면 목록은 [X0,B2,Y3]이다. 묶음 2가 B2를 끝내면 기준 번호가 2여야 한다. 자리가 채움으로 남으면 1로 잘못 정규화했다.
- **c6a3-D2 World allocator 전수(c6a-D4 구성 정정):** 편집 World의 배치 목록(`actors_`) Actor는 장부 칸이 없다(Prefab 16.32.3절 — 장부 칸 Actor는 spawned 목록이다). 그래서 32.75절 c6a-D4의 "장부 칸이 있는 배치 Actor 셋"은 한 World로 만들 수 없다. 두 구성으로 나눈다.
  - 편집 World 배치 Actor 셋의 가운데를 재생성한다. 순서를 본다.
  - 게임 World에서 장부 칸 묶음으로 편입한 Actor 셋의 가운데를 재생성한다. 장부 계수를 본다.
  - 둘 다 World allocator(기록 allocator 포함)의 n번째 할당을 실패시키고 Capture → End → Spawn → Restore → Finish를 밟는다. 실패한 단계는 OutOfMemory다. Restore 실패면 처리기처럼 새 Actor를 재생성 끝내기로 버린다(c6a3-D1). 그 뒤 `ReleaseRegenerationSlot`(옛 Actor)과 한 프레임을 거친다.
  - 결과는 다음 셋 가운데 하나다. 순서는 원래이거나, 가운데가 빠진 원래 순서다.
    - End 전 실패: 옛 Actor가 살아 있고 칸을 쥔다. release는 없다.
    - 새 Actor가 끝까지 만들어짐: 새 Actor가 칸을 쥔다. release는 없다.
    - 그 밖: release가 한 번이다(옛 handle이면 Spawn 실패, 새 handle이면 버림·생성 끝 실패).
  - 어느 경우든 자리가 남지 않는다. 다음 재생성 끝내기에 Error 로그가 없다. 상한 안에서 실패가 닿지 않는 시도에 이른다.
- **c6a3-D3 실행 중 부분을 잃은 수(c6a-D6 시험):** ScriptWorld 재생성 fixture가 World를 다른 allocator로 열 수 있게 한다(`Open(worldAllocator)`). Rig에 실행 중 Counter(값 9)를 더하고, 소유 component를 더하는(Grow) reload를 World allocator n번째 할당 실패로 전수한다.
  - 결과는 성공이거나 OutOfMemory 거부다.
  - 재생성 표지가 남지 않고 다음 Tick이 정상이다.
  - 성공에서 새 Rig에 실행 중 Counter가 없으면 `regenerationLostParts`가 1이고, `values.lost`가 Counter 보관 값 수만큼 는다. "could not be made again" 로그가 있다.
  - 그런 시도가 적어도 하나 있다(실행 중 부분 다시 만들기 실패가 World 할당 실패로 일어난다).
- **c6a3-D4 처리기 경로 장부(32.76절 c6a3 더함):** 같은 전수에서 Rig을 장부 칸 묶음(칸 5·9)으로 편입해 만든다. 시도마다 다음 Tick 뒤 "장부 release 수 + (그 Entity의 살아 있는 Actor가 칸 5를 쥐면 1)"이 1이다. End 뒤 거부(옛 revision으로 다시 만듦)·Spawn 실패·버림 모두 `Reset`이 자리를 놓아 칸이 한 곳에만 있다.
- **c6a3-D5 c6a2 리뷰 반영:**
  - should 1 — 이름이 정체인 출처: 선언 subobject(ClassSubobject — 선언 칸 이름)와 prefab 노드(PrefabNode — override 경로 키)는 이름이 정체다. 옛 이름을 다른 객체가 쥐면(이름 놓기 실패 — Warning만 남는다) 새 이름으로 만들면 선언 칸·노드와 맞지 않는 객체가 된다. 그래서 `AddComponentAt`은 이 두 출처에서 이름을 지킬 수 없으면 Error 로그 뒤 AlreadyExists로 실패한다. 처리기는 그 부분을 잃은 것으로 센다. 그 밖의 출처는 지금처럼 Warning 뒤 새 이름이다.
  - nit 3 — 새 component가 SceneComponent가 아니면(reload가 기반을 바꿨다) component 기록의 앵커 되쓰기를 건너뛴다. 옛 root였으면 Actor 되쓰기가 클래스 root에 둔다. 전에는 거짓 Warning이 났다.
  - nit 4 — Capture의 앵커 조회는 NotFound(앵커 없음)만 "없음"이고, 그 밖의 오류는 기록 실패다.
- **시험:**
  - `ActorRegeneration_EditWorldAllocationFailures`, `ActorRegeneration_LedgerAllocationFailures`(c6a3-D2).
  - `ActorRegeneration_LostFreshActorCountsAsMissing`(nit 2): 앞 묶음에 아직 만들지 않은 Y3도 둔 [X0,A1,B2,Y3,Z4]에서 A'을 잃은 뒤 Y'·B' 순서로 만들어도 [X,B,Y,Z]다.
  - `ActorRegeneration_IdentityNameNotReplaced`(should 1): 선언 subobject 단독 재생성에서 옛 이름을 다른 객체가 쥐면 `AddComponentForRegeneration`이 AlreadyExists이고 Error 로그다. Default 출처는 Warning 뒤 새 이름이다.
  - `ActorRegeneration_DiscardedActorReleasesOnce`(c6a3-D1): Restore 뒤 새 Actor를 재생성 끝내기로 버리면 Error 로그가 없고 release가 새 handle로 한 번이다. 같은 묶음의 다른 Actor가 뒤에 만들어져도 순서가 맞다. 옛 자리를 놓으면 표가 빈다.
  - `ScriptWorld_RegenerationWorldAllocationFailures`(c6a3-D3·D4).

### 32.78 EI6c6a4 — c6a3 리뷰 반영(개정 312)

2026-12-15 1c6985f37(c6a3) 리뷰(must 없음, should 1, nit 1, 시험 보강 둘)를 반영한다:

- **c6a4-D1 버리기 묶음의 할당(리뷰 should 1):** 재생성 끝내기는 자리 용량을 확보하기 전에 버리는 Actor의 자리를 "채우지 않음"으로 바꿨다. 그리고 용량은 묶음의 Actor 수만큼 확보했다. 그래서 표가 꽉 찬 상태에서 확보가 실패하면 자리는 되돌려졌는데 새 Actor는 끝나지 않고 목록에 남았다. 그러면 뒤 Spawn의 끼울 번호가 어긋났다.
  - 이제 용량은 자리를 만들 Actor(Constructed가 아닌 것)만큼만, 무엇이든 바꾸기 전에 확보한다. 버리기만 하는 묶음은 할당하지 않는다.
  - 자리 되돌리기는 끝내기 앞이 아니라 레코드 삭제(`UnfillRegenerationSlot`)가 맡는다. 끝내기가 실패하면 아무것도 바뀌지 않는다.
- **c6a4-D2 자리가 새 Actor를 안다(리뷰 nit 2):** 자리에 채운 새 Actor handle(`fresh`)을 둔다. 레코드 삭제는 Entity가 아니라 그 handle로 자리를 찾아 되돌린다. 재생성 끝내기의 "놓지 않은 자리" 검사도 끝내는 Actor가 그 자리의 `fresh`이면 버리기로 본다. 그래서 같은 Entity의 다른 레코드가 지워져도 자리가 잘못 바뀌지 않는다.
- **c6a4-D3 시험 보강:**
  - `ScriptWorld_RegenerationWorldAllocationFailures`가 새 Rig의 실행 중 Counter 유무와 `regenerationLostParts`를 서로 맞춰 본다. Counter가 없으면 잃은 부분 1이다(버림으로 세면 실패한다).
  - 같은 시험이 시도마다 World를 닫고 열린 자리 Error가 없는지 본다(`Reset`이 자리를 놓았다).
  - `ActorRegeneration_DiscardAndLossKeepOrder`: 한 묶음에서 버리기(이어지는 할당이 모두 실패해도 버리기 끝내기는 할당하지 않는다)와 생성 끝 뒤 잃기가 섞여도 남은 순서가 맞다.

### 32.79 EI6c6b 상세 — Prefab 장부 handle·고아 보존(개정 313)

2026-12-15 코드 확인으로 32.73절 c6-D4와 32.75절 c6b 보강을 구체화한다.

- **c6b-D1 끝난 객체 판정(World):** 32.75절은 "remap이 옛 handle을 그대로 돌려주고 World 장부에 없는 객체"를 끝난 객체로 정했다. 그런데 Prefab 노드에는 component가 아닌 Inner 객체(추가 Object 노드·선언 subobject의 Inner)도 있다. 이 객체는 World 장부에 처음부터 없으므로 장부 조회로는 "끝남"과 "장부 밖"을 가르지 못한다. 그래서 World가 이번 재생성 묶음이 끝낸 객체를 직접 기억한다.
  - 재생성 끝내기(`EndActorsForRegeneration`·`EndComponentsForRegeneration`·`EndForRegeneration`)는 끝내는 Actor와 component를 표(`regenerationEnded_`)에 넣는다. 표 용량은 검사 뒤·끝내기 전에 확보한다(할당 실패면 아무것도 끝내지 않은 OutOfMemory — c6a4-D1과 같은 규칙). 버리는 새 객체(Constructed Actor·component)는 넣지 않는다. 그 handle을 가리키는 장부 밖 handle은 참조 교체 전에는 없고(참조 교체 뒤 버림은 c6b-D6 한계), 버리기만 하는 묶음은 할당하지 않는다(c6a4-D1).
  - 새 `World::IsEndedForRegeneration(object)`는 object나 그 Outer 사슬의 객체가 표에 있으면 참이다(Inner 객체는 소유 component·Actor와 같이 끝났다). Registry에서 이미 회수된 handle도 표로 판정한다(Outer 사슬은 살아 있는 동안만 따라간다).
  - 표는 `RemapRegeneratedHandles`가 listener를 다 부른 뒤 비운다(그 묶음의 참조 교체가 유일한 소비자다). Shutdown도 비운다. 참조 교체 전에 묶음이 거부되면(End 뒤 거부) 표가 다음 묶음까지 남는다. 다음 묶음의 참조 교체가 그 객체를 끝난 것으로 보는 것은 맞다(실제로 끝났다).
- **c6b-D2 PrefabWorld listener(c6-D4 구현):** `PrefabWorld::Create`는 장부를 묶은 뒤 재생성 handle listener를 더한다(실패면 장부를 풀고 실패). 소멸자가 지운다. listener는 추적 인스턴스마다 `nodes`·`added[].handle`·`actors`·`attachParent`를 돈다.
  - `fresh = remap(user, h)`가 h와 다르면 바꾸고 센다.
  - 같고 `IsEndedForRegeneration(h)`이면 null로 둔다(만들지 않은 노드와 같다 — `FindPrefabNode` NotFound). `actors`에서는 항목을 지운다(장부 release가 이미 `liveActors`를 줄였다 — 32.75절).
  - `attachParent`가 끝났으면 null로 두고 Warning이다(인스턴스 원점이 Level 기준이 된다).
- **c6b-D3 고아 보존(c6-D4):** 끝나서 null이 된 노드를 가리키는 override는 수집이 "삭제한 노드"로 오해하면 안 된다. 노드를 잃은 것은 reload이지 사용자가 지운 것이 아니다.
  - 원형 노드 index를 인스턴스 항목의 새 목록 `lostNodes`(오름차순·중복 없음)에 넣는다. 추가 노드 j를 잃으면 `unapplied`에 (Added, j)를 넣는다.
  - 그 노드를 주소로 가진 `values`·`keys` 항목을 `unapplied`에 넣는다(정렬·중복 없음 유지). 집합 주소 a를 노드로 바꾸는 규칙: a ≤ `archetypeNodes`면 `archetype->FindNode(addresses[a-1].instancePath, addresses[a-1].node)`의 원형 index, 아니면 추가 노드 a − `archetypeNodes` − 1이다. 원형에 없는 주소는 이미 고아다(spawn이 `unapplied`에 넣었다).
  - 인스턴스마다 `PrefabOverrideOrphaned` Warning 하나(잃은 노드 수·더한 항목 수)를 낸다.
  - 할당 실패면 Error 로그 뒤 인스턴스에 `unappliedIncomplete`를 표시한다. 그 인스턴스의 수집은 Error 로그 뒤 실패한다(고아 override를 조용히 잃지 않는다 — 32.75절 c6b 보강). 표시는 그 인스턴스를 다시 spawn(원형 다시 해석·배치 동기화)할 때 사라진다.
- **c6b-D4 수집(PrefabEditor):** 수집 입력에 `lostNodes`와 `incomplete`를 더한다. 세 호출자(적용 계획·중첩 편집·배치 동기화)가 인스턴스 항목의 값을 넘긴다.
  - `incomplete`면 Error 로그 뒤 실패(InvalidArgument)다.
  - 잃은 원형 노드는 삭제로 적지 않는다(`removed`에 넣지 않는다). 선언 subobject의 "삭제 불가" 오류도 내지 않는다.
  - 뿌리 검사는 잃은 최상위 root를 있는 것으로 센다.
  - 옮긴 항목(`unapplied`)의 노드가 잃은 노드면 버리지 않고 옛 주소 그대로 옮긴다(Warning 없음).
- **c6b-D5 c6a4 리뷰 반영(afcdbda8d — must 없음, should 1, nit 1):**
  - should 1 — "놓지 않은 자리" 검사의 버리기 예외(`fresh`가 끝내는 Actor)는 Constructed Actor에만 쓴다. 생성을 끝낸 새 Actor를 자리가 열린 채 다시 끝내면(겹친 묶음·샌 자리) 전처럼 계약 위반이다(Error 뒤 놓는다). 예외를 모든 Actor에 쓰면 같은 Entity에 열린 자리가 둘이 되어 다시 만든 Actor가 칸 없는 앞 자리를 받고 장부 칸이 뒤 자리에 남았다(살아 있는 Actor가 장부에서 빠진다).
  - nit 2 — `ActorRegeneration_DiscardAndLossKeepOrder`는 버리기 끝내기가 할당 실패 속에서도 성공함을 단언한다(되돌아가는 길을 지운다).
  - 빠진 시험 — `ActorRegeneration_RegenerateFreshWhileSlotOpen`: 앞 묶음 자리가 열린 채 생성을 끝낸 A'을 다시 재생성하면 Error 하나, 다시 만든 A''이 칸을 쥐고 release가 없다.
- **c6b-D6 한계:** 참조 교체 뒤 버린 새 Actor(생성 끝 실패)의 노드는 listener가 이미 새 handle로 바꾼 뒤라 다음 수집에서 삭제로 보인다. 생성 끝 실패는 할당 실패뿐이고 Error 로그가 남는다. 원형을 다시 해석하면(PF7 전파) 노드가 다시 생긴다.
- **시험:**
  - `PrefabRegeneration_ListenerMovesNodes`: 추적 인스턴스(선언 subobject Part·Logic을 가진 SubobjectActor, Part.setting·Logic.level 값 override)를 수동 재생성(Capture → End → Spawn → Restore → Remap → Finish)한다. Part를 짝에서 빼면 `FindPrefabNode`는 Actor·Logic이 새 객체, Part는 NotFound다. `liveActors`·장부 칸이 그대로다. `lostNodes`가 Part index, `unapplied`가 Part.setting 항목, Warning 하나다.
  - `PrefabRegeneration_LostActorKeepsOverrides`: 두 Actor 인스턴스에서 하나를 다시 만들지 않고 자리를 놓으면 `actors`에서 빠지고 `liveActors` 1, 그 Actor 노드들이 `lostNodes`이고 그 override가 `unapplied`에 있다(Actor를 모두 잃으면 항목이 사라진다 — 지운 인스턴스와 같다).
  - `PrefabRegeneration_ListenerRemovedWithWorld`: PrefabWorld를 지운 뒤 재생성해도 listener가 불리지 않는다(같은 listener를 다시 더할 수 있다).
  - `PrefabRegeneration_AllocationFailureMarksIncomplete`: 참조 교체 중 PrefabWorld 할당이 실패하면 handle은 옮기고 `unappliedIncomplete`·Error 로그 하나다.
  - `PrefabRegeneration_CollectKeepsLostNode`(PrefabEditor): 재생성이 잃은 Actor 노드는 저장 집합의 `removed`에 없고 그 값이 옛 주소째 옮겨져 다시 spawn하면 적용된다. `PrefabRegeneration_CollectRefusesIncomplete`: `incomplete`·정렬되지 않은 `lostNodes`면 InvalidArgument다.

### 32.80 EI6c6c 상세 — 재생성 쌍 보고(개정 314)

2026-12-15 코드 확인(32.73절 c6-D5·32.75절 c6b·c6c 보강). 지금 R3 재생성 결과는 수(`regenerated`·`regenerationLost`·부분 수)만 보고한다. 옛 객체와 새 객체의 쌍은 `FinishRegeneration` 안의 지역 배열이라 reload가 끝나면 사라진다. 편집기(EI6f)는 선택 집합·거래 기록의 handle을 옮겨야 하므로 쌍과 짝 없이 끝난 객체가 필요하다. UE는 재인스턴스 뒤 `FReplaceInstancesOfClassParameters`의 옛→새 표로 편집기 선택을 바꾸고 거래 버퍼의 참조를 옮긴다.

결정:

- **c6c-D1 runtime이 쥐는 결과:** `ScriptRegeneration.h`에 `ScriptRegenerationOutcome`을 더한다.
  - `pairs`: 생성을 끝낸 새 객체의 (옛, 새) 쌍이다. 뿌리(Actor·단독 component)와 짝 지은 부분(선언 subobject·실행 중 component)을 담는다. 순서는 묶음 item 순이고, 각 뿌리 뒤에 그 부분이 목록 순으로 온다.
  - `ended`: 재생성으로 끝났는데 짝이 없는 옛 객체다. 잃은 뿌리와 그 부분 전부, 만든 뿌리에서 버리거나 잃은 부분이다. 순서는 pairs와 같은 규칙이다.
  - `incomplete`: 목록을 다 담지 못했다(할당 실패). 수 보고는 그대로 맞다.
  - `ScriptRuntime::LastRegeneration()`이 돌려준다. span은 runtime이 쥔 배열을 가리키고 이 runtime에 닿는 다음 reload(단독·공유), `ReleaseWorld`, runtime 소멸까지 유효하다.
  - 성공한 reload와 종료 뒤 거부(옛 revision으로 다시 만든 객체 — c4b-D6) 모두 채운다. 다시 만든 객체도 새 handle이라 편집기는 옮겨야 한다.
  - reload가 이 runtime에 닿으면 처음에 비운다. 공유 요청(`ScriptTypeShare::ReloadModules`)은 사슬 앞에서 모든 runtime을 비운다. 그래서 재생성이 없었던 reload는 빈 결과다.
- **c6c-D2 채우기:** `FinishRegeneration`이 생성 끝 단계 뒤(`Finish` 실패가 새 객체를 지운 뒤), 처리기 `Reset` 전에 채운다. 각 item의 `fresh`·부분의 `fresh`가 그때 최종 값이다. 두 배열을 item 수 + 부분 수만큼 미리 확보한다. 확보에 실패하면 두 배열을 비우고 `incomplete`를 세우고 Error 로그를 남긴다. 조용히 줄인 목록을 주지 않는다.
- **c6c-D3 session 보고:** `ScriptSessionReload`에 `regeneration`(`ScriptRegenerationOutcome`)을 더한다.
  - runtime reload를 부른 적용(성공·거부)이면 그 runtime의 `LastRegeneration()`을 담는다. runtime에 닿기 전 거부(경로 없음·`@cvar` 등록 실패·할당 실패)와 runtime이 없는 적용은 빈 결과다.
  - 관찰자가 받는 값과 `LastReload()`가 같다. span은 다음 `ApplyPendingReload`까지 유효하다. `EndWorld`(두 방식 모두)와 `Close`는 비운다. 옛 World의 handle이고 Travel에서도 다음 World와 무관하기 때문이다.
  - 공유 사슬의 다른 runtime 몫은 그 runtime의 `LastRegeneration()`에 있다. session은 자기 runtime 몫만 담는다. 보고의 수(`report`)는 지금처럼 사슬 합이 아니라 session의 runtime reload 결과다.
- **c6c-D4 종류 구분 없음:** 쌍에 Actor·component·부분 종류를 담지 않는다. 관찰자가 World로 알 수 있다. EI6f 선택·거래는 handle 교체만 한다.
- **c6c-D5 c6b 리뷰 반영(a0937b64b — must 1·should 1·nit 3):**
  - must 1 — 짝 없는 묶음의 listener: 지금 runtime은 쌍이 있을 때만 `ReplaceHandles`를 부르고, 처리기도 쌍이 비면 `RemapRegeneratedHandles`를 건너뛴다. 그래서 묶음의 item을 모두 잃으면 Prefab listener가 불리지 않는다. 추적 인스턴스에 다른 Actor가 남아 있으면 끝난 handle이 `nodes`에 남고 `lostNodes`·`unapplied`가 비어, 다음 수집이 그 노드를 사용자 삭제(`removed`)로 적는다. 이제 runtime은 객체를 끝낸 묶음(`FinishRegeneration`)이면 쌍이 비어도 `ReplaceHandles`를 부른다. 처리기는 쌍이 비어도 `RemapRegeneratedHandles`를 부른다(항등 remap — listener가 `IsEndedForRegeneration`으로 가린다). 옮김 표(`BuildMoves`) 할당이 실패해도 Error 로그 뒤 빈 표(항등)로 부른다. 그 경우 장부 handle은 옮기지 못하지만, listener가 끝난 객체를 잃은 노드로 남긴다. 그리고 재생성 끝낸 객체 표가 늘 비워진다.
  - should 2 — 펼치기 계열(층별 펼치기·중첩 층 빼기 — PrefabUnpackLayers)이 새 항목에 `lostNodes`를 옮기지 않고 `unappliedIncomplete`를 거부하지 않는다: c6c2에서 한다(아래 c6c-D6).
  - 리뷰 중 찾은 c6b 결함 — 중첩 층 빼기(PrefabNestedEdit)는 다음 원형 A'의 노드 번호로 수집한다. 그런데 `record.lostNodes`는 지금 원형 번호다. 그것을 그대로 넘겨 범위 검사에 걸리거나 엉뚱한 노드를 잃은 것으로 봤다. 노드 대응을 만들 때 A' 번호로 옮긴다(오름차순). 시험은 c6c2의 층 시험과 함께 한다(같은 중첩 fixture).
  - 원형 바꿔 끼우기(`RebindInstanceArchetype` — 제자리 갱신)는 노드 모양이 같은 원형만 받으므로 `lostNodes` 번호가 그대로 맞다. 다시 spawn하는 경로(Respawn·Rebase·MakeVariant·Apply)는 수집(`CapturePrefabPlacement`)을 거쳐 이미 `lostNodes`를 쓴다.
  - nit 4 — `IsEndedForRegeneration` 주석: Outer 사슬은 회수 전까지(GC Sweeping 중 cutoff 포함)만 따라간다.
  - nit 3(잃은 노드 기록 할당 실패면 Warning의 수가 적다 — `unappliedIncomplete`가 수집을 막으므로 결과는 맞다)·nit 5(c6b-D6 한계)는 그대로 둔다.
- **c6c-D6 나눔:** c6c1 — c6c-D1–D5(보고·must 1·nit 4). c6c2 — 펼치기 계열의 잃은 노드·`incomplete`(c6b 리뷰 should 2). 층별 펼치기·중첩 층 빼기가 만드는 새 항목은 옛 항목 노드 번호를 새 번호로 바꿔 `lostNodes`를 옮긴다. 잃은 추가 노드의 `unapplied`(Added) 항목도 같은 방법으로 옮긴다. `unappliedIncomplete`인 인스턴스는 거부한다(Error 로그·InvalidArgument). 완전 펼치기(PrefabUnpack)는 override를 버리는 조작이라 받는다. 다만 `incomplete`면 거부한다. 세부는 c6c2 코드 확인 때 정한다.
- **시험:**
  - `ScriptWorld_RegenerationReportsPairs`: Grow reload의 관찰자가 (옛 Rig→새 Rig), (옛 Gear→새 Gear) 둘을 이 순서로 받고 `ended`는 비었다. `LastReload()`와 runtime `LastRegeneration()`이 같은 내용이다. 같은 프로그램을 다시 요청하면(할 일 없음) 빈 결과다.
  - `ScriptWorld_RegenerationReportsEndedPart`: Shrink reload는 (옛 Rig→새 Rig) 하나와 `ended` {옛 Gear}다.
  - `ScriptWorld_RegenerationIsolatesAwakeFault` 보강: Awake fault로 잃은 Walker는 `ended`에 있고 `pairs`에 없다. 살아남은 Walker는 (옛→새) 쌍이다.
  - `ScriptWorld_RegenerationRemapsWhenAllLost`(c6c-D5 must 1): Walker 하나만 있는 묶음에서 그 Walker를 Awake fault로 잃으면 World handle listener가 한 번 불리고, 그 안에서 옛 Walker가 `IsEndedForRegeneration`이다. 결과는 `pairs` 비었음·`ended` {옛 Walker}다. Awake fault는 옮긴 뒤의 생성 끝 실패라 remap은 버려질 새 Walker를 준다(c6b-D6 한계). 짝 0개 경로는 아래 할당 실패 전수가 센다.
  - `ScriptWorld_RegenerationAllocationFailures` 보강: 성공·거부 시도마다 결과가 `incomplete`이거나, 재생성했으면 (옛 Rig→지금 Rig) 쌍이 있고, 잃었으면 옛 Rig이 `ended`에 있다. 종료 뒤 거부(지금 Rig이 옛 Rig과 다름)도 그 쌍이 있다. `incomplete` 시도가 있고 그때 Error 로그다. World handle listener는 객체를 끝낸 시도(성공·종료 뒤 거부)마다 한 번, 끝내기 전 거부면 0번 불린다(옮김 표 할당 실패 포함 — must 1). 짝 0개로 끝난 시도(표 확보 실패로 모두 잃음)가 있다.

### 32.81 EI6c6c2 상세 — 한 층 풀기의 잃은 노드(개정 315)

2026-12-15 코드 확인(32.80절 c6c-D6, c6b 리뷰 should 2). 다시 만드는 추적 항목 경로를 모두 봤다:

- 원형 바꿔 끼우기(`RebindInstanceArchetype`)는 노드 모양이 같아 번호가 그대로다.
- 다시 spawn하는 경로(Respawn·Rebase·MakeVariant·Apply)는 수집을 거친다(이미 `lostNodes`를 쓴다).
- 중첩 층 빼기는 c6c1에서 고쳤다.
- 완전 풀기(PrefabUnpack)는 override를 모두 버리는 조작이라 잃은 노드를 옮길 곳이 없다. `unappliedIncomplete`는 버린 항목 수 보고만 덜 정확하게 하므로 받는다.
- 남는 것은 한 층 풀기(`BuildPrefabUnpackLayers` — PrefabUnpackLayers.cpp)다. 직속 중첩 층마다 새 항목 J를 만들면서 노드 handle은 옛 항목에서 옮긴다. 그런데 잃은 노드 표시(`lostNodes`)와 그 override의 `unapplied`는 옮기지 않는다. 그래서 J의 다음 수집이 잃은 노드를 사용자 삭제(`removed`)로 적고 override를 버린다.

결정:

- **c6c2-D1 잃은 원형 노드:** J 노드 k가 옛 항목 노드 at과 짝이고 at이 옛 `lostNodes`에 있으면 k를 J `lostNodes`에 더한다(k 오름차순으로 돈다 — 정렬이 지켜진다).
- **c6c2-D2 잃은 추가 노드:** J 추가 노드 i가 다음 중 하나면 잃은 노드다. J `unapplied`에 (Added, i)를 더한다(그 노드는 다시 spawn하면 만들어지거나 고아로 남는다 — 수집이 옛 주소째 옮긴다).
  - 옛 항목 추가 노드 mine과 짝인데 handle이 null이고, 옛 `unapplied`에 (Added, mine)이 있다.
  - 옛 원형 노드 at을 넘겨받았는데 at이 옛 `lostNodes`에 있다.
- **c6c2-D3 잃은 노드의 값·키:** merged의 값·키 항목 주소가 J의 잃은 원형 노드나 잃은 추가 노드면 J `unapplied`에 더한다. 지금 셈(고아 칸·타입 버전 다름)과 같은 갈래에서 하므로 (kind, entry) 순서와 중복 없음이 지켜진다.
- **c6c2-D5 c6c1 리뷰 반영(9d2326f10 — must 없음, should 2·nit 2):**
  - should 1 — session span 수명: `ScriptSessionReload.regeneration`이 runtime 배열을 가리켰다. 그런데 이 runtime을 포함한 공유 reload(`ScriptTypeShare::ReloadModules`)가 비우거나 다시 할당하면, 다음 `ApplyPendingReload` 전에도 엉뚱한 값이나 놓인 메모리를 가리킨다. 이제 session이 결과를 자기 배열 둘로 복사해 쥔다. 복사 할당이 실패하면 두 목록을 비운 채 `incomplete`와 Error 로그다. 수명은 문서대로 다음 적용·`EndWorld`·`Close`까지다.
  - should 2 — 옮김 표 없이 부를 때: c6c1은 `BuildMoves` 할당 실패면 빈 표(항등)로 불렀다. 그래서 다시 만든 객체도 listener에 "끝났고 옮겨지지 않음"으로 보여, Prefab이 그 노드를 잃은 것으로 적었다. 이제 표가 없으면 쌍 목록을 선형으로 찾는 remap을 쓴다(할당 없음). 짝은 옮기고 끝난 객체만 잃은 것으로 남는다. 짝 없는 옛 Actor root → 새 root 항목만 빠지고, 그 handle은 끝난 root를 가리킨다(Error 로그가 알린다).
  - nit 3 — `ScriptRegenerationOutcome` 주석: `ended`는 의도한 버림(새 revision이 지운 부분)과 실패로 잃은 부분을 구분하지 않는다.
  - nit 4 — 중첩 층 빼기의 번호 옮기기는 A' 노드와 지금 원형 노드가 일대일이다(`FindNode`가 주소 하나에 노드 하나). 아래 시험이 확인한다.
- **c6c2-D4 incomplete:** 옛 항목이 `unappliedIncomplete`면 J도 그 표시를 받는다. 잃은 노드 목록이 모자랄 수 있으므로 J의 수집이 거부한다(c6b-D4와 같다). 풀기 자체는 막지 않는다. 본문은 추적을 떠나고 J는 같은 판정을 받는다.
- **시험:**
  - `PrefabRegeneration_UnpackOneLevelKeepsLostNode`: Outer 인스턴스의 중첩 층 Actor leafA(저작 O score)를 재생성으로 잃은 뒤 한 층 풀면 J `lostNodes`가 하나, J `unapplied`에 leafA score 값이 있다. J 저장(CapturePrefabPlacement)은 `removed`가 비었고 leafA 값을 옛 주소째 옮긴다.
  - `PrefabRegeneration_UnpackOneLevelKeepsLostAdded`: 중첩 층 leafRoot 아래 O 추가 SaveComponent(withPart)를 잃게 한다. 방법은 leafRoot Actor 재생성이다. 잃은 추가 노드의 `unapplied`(Added)가 J로 옮는다.
  - `PrefabEditing_RemoveNestedKeepsLostNode`(c6c1 중첩 층 빼기 고침): V에 Duo 층 셋이 있다(층 순서는 더한 순). 둘째 층 extra의 score를 셋째 층을 더하는 다시 spawn으로 추적 집합에 기록한 뒤 그 Actor를 재생성으로 잃고 첫 층을 뺀다. 그러면 둘째 층 extra의 번호가 바뀌는데(그래서 번호 옮기기를 가려낸다), 빼기가 성공하고 다시 spawn한 extra가 그 score를 받는다.
  - `ScriptWorld_RegenerationAllocationFailures` 보강(c6c2-D5 should 2): World handle listener가 옛 Rig의 remap 결과를 적는다. 재생성한 시도마다 그 값이 지금 Rig이다(옮김 표 할당 실패 시도 포함).
  - `ScriptWorld_RegenerationSessionKeepsOutcome`(c6c2-D5 should 1): session reload(Grow) 뒤 같은 runtime에 직접 다시 reload(Shrink)해 runtime 결과가 바뀌어도, session `LastReload().regeneration`의 쌍 둘이 그대로다. 공유 reload가 runtime 결과를 바꾸는 것과 같은 경로다.
  - incomplete 물려받기는 시험하지 않는다. 편집 장면(SaveScene)의 PrefabWorld에 실패 주입 allocator가 없다. c6b의 실패 주입 시험은 PrefabWorld 단독이다. 같은 대입 한 줄이다.
