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
