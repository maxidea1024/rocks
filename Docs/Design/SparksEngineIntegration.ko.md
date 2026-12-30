# Sparks 엔진 연동 요구 목록

기준일: 2026-12-22 · 개정 17 · 상태 확인 기준 커밋: `8eb9908a9`(feature/engine-runtime)

이 문서는 [Sparks 언어](SparksLanguage/README.ko.md)(이하 SL)를 엔진에 붙일 때 엔진·도구 쪽에 있어야 하는 것을 모아 둔 목록이다. Sparks는 엔진 요소와 무관한 **언어 코어**를 먼저 구현하고(SL 18.2절 LC0–LC9), 엔진 쪽이 준비되는 대로 **연동 단계**를 하나씩 더한다(3절 EI1–EI10). 언어 코어 LC0–LC7과 LC9는 이 목록의 어느 항목도 기다리지 않는다. LC8(CLI·언어 서버)만 표준 입출력 API(2.6절 SE-B7)를 기다린다. LC9(AOT)는 미루므로(SL SD77) LC8 다음은 이 목록의 항목이 갖춰진 연동 단계다.

## 1. 운영 규칙

- 항목마다 요구, 현재 상태, 확인 근거(파일), 그 항목이 필요한 연동 단계, 설계 정본을 적는다. 상태는 코드로 확인한 것만 적고, 확인 기준 커밋은 머리말에 둔다.
- 언어 코어를 구현하다 엔진에 새로 필요한 것이 드러나면 코어 안에서 우회하지 않고 이 목록에 항목을 더한다. 코어는 host 경계(SL 18.1절) 뒤의 가짜 host로 계속 진행한다.
- 엔진 쪽 작업이 끝나면 상태를 "있음(커밋)"으로 바꾼다. 한 연동 단계의 항목이 모두 "있음"이 되면 그 단계를 착수할 수 있다.
- 각 요구의 설계 정본은 해당 시스템 문서다. 이 문서는 색인이며 설계를 다시 적지 않는다.
- 상태 표기: **있음**(코드에 있다), **일부**(일부만 있다 — 빠진 것을 적는다), **없음**(코드에 없다), **설계만**(설계 문서만 있다), **확인 필요**(이번에 코드로 확인하지 못했다).

## 2. 요구 목록

### 2.1 리플렉션·메타 컴파일러

| ID | 요구 | 상태 | 확인 근거 | 단계 | 정본 |
|---|---|---|---|---|---|
| SE-R1 | 함수 리플렉션(CU2): `ROCKS_FUNCTION` 매크로, 인자·반환 schema, FunctionId 발급, 호출 thunk 생성 | 있음 | FR1 구현(`ROCKS_FUNCTION` — `Meta/Annotations.h`, 실행 schema `TypeSchema::functions`, 생성 frame·thunk, `Object/FunctionCall.h`, ID 명세 `function` kind — engine-runtime 28dc760e). 재정의 FR3은 ScriptRuntime EI10a–d(2026-12-18 — `ScriptOverridable`·생성 대리 `ScriptProxy<X>`·`baseCalls`). 바인딩 FR4는 EV1a, 표시 메타 FR2는 남음 | EI1·EI2 | [함수 리플렉션](FunctionReflection.ko.md)(CU2 — 이 세션이 맡음, 2026-11-26), UiToolkit CU2, SL 10절 |
| SE-R2 | 이벤트 필드(CU3): `Event<Args...>` 필드(안쪽이 Core `MulticastDelegate`)를 `FieldKind::Event`로 분류, 인자 이름 `Params` 지정자 — 설계 [이벤트 리플렉션](EventReflection.ko.md)(이 세션이 맡음, 2026-11-26) | 있음(EV1b–EV3a — `Event<Args...>`·`FieldKind::Event`·`Params`·저장), Sparks 노출은 EV4(EI1c — SparksBinding 9절) | `MetaSchema/Public/Meta/TypeSchema.h` `FieldKind::Event`, `Object/Event.h` | EI1·EI3 | UiToolkit CU3, SL 10.1절 |
| SE-R3 | 스크립트 지정자: 클래스 `ScriptExtensible`, 필드 `ScriptName`·`ScriptWritable`, 함수의 lane·효과·자원 정책·파괴 지연·`NoFatalOnInput`·초당 값 인자, `TryX` → `X` 이름 규칙 | 일부 | 타입·필드 지정자는 있다(EI1a — `ScriptType`·`NotScriptType`·`ScriptExtensible`·`NotScriptExtensible`·`ScriptReadOnly`·`ScriptWritable`·`ScriptName`, `Programs/Rocks.MetaCompiler/Specifiers.cs`). 함수 지정자도 있다(EI1b — `ScriptCallable`·`ScriptName`·`ScriptEffects`·`ScriptOneShot`·`ScriptPerSecond`, `TryX` → `X` — `ScriptCallable`이 `NoFatalOnInput`·Game lane을 약속, 파괴 대기 대상의 비 const 호출 건너뛰기는 EI2 host — `ScriptHost::SetPendingDestroyQuery`(World 파괴 지연을 EI3가 채운다), SparksBinding 7절). lane·스레드 안전·결정성 등 실행 계약 key는 EI2 | EI1 | [SparksBinding](SparksBinding.ko.md) EI1a, SL 10.2·10.3절 |
| SE-R4 | binding schema 출력: 메타 컴파일러가 모듈마다 `.sparkbind.json`을 생성한다(형식은 SL 10.2절 "binding schema 파일 형식", LC2a 확정 — 함수의 `overridable`(재정의 가능 가상 함수, SD65)은 LC2b, 문맥 이름의 타입 `World`·`PlaySession`·`InputSystem`·`Connection`(SL §3.10)은 LC2c, 효과·lane·자원 정책 key는 LC3 이후 더한다) | 일부 | 타입·필드·enum의 `.sparkbind.json` 생성은 있다(EI1a — `SparksBinding.cs`, `<out>/Metadata/<M>.sparkbind.json`, 시험 `Meta.SparksBinding*`·`SparksBinding_EngineSchemasCompile`). 함수(EI1b — schema `functions`)·이벤트(EI1c — schema `events`)·필드 `changed`(CN4)도 있다. 함수 `overridable`·`abstract`·IR-D14 `interface`는 EI10a(2026-12-17)가 낸다. 남은 것은 EI1d의 계산 속성과 단위·범위(SE-R6) | EI1 | [SparksBinding](SparksBinding.ko.md) EI1a, SL 10.2절 |
| SE-R5 | interface 표(CU9): `TypeInfo`의 interface 목록·slot 표, C++ `ROCKS_INTERFACE` | 있음 | [Interface 리플렉션](InterfaceReflection.ko.md) IF1a–IF2(2026-12-02): `ROCKS_INTERFACE`·구현 표·`ObjectCast`·interface 함수 thunk·binding schema `interfaces`·`scriptImplementable`. Sparks class의 구현 dispatch IF3은 ScriptRuntime EI10e(2026-12-18 — `ScriptImplemented` 항목·thunk 분기) | EI2 | SL 10.3절 |
| SE-R6 | 편집 메타(CU1): 강제 범위(Min·Max), 편집 범위·단위·편집 조건 | 일부 | 필드 지정자 `Category`·`DisplayName`·`ReadOnly`·`MaxElements`는 있다(`Specifiers.cs`). 범위·단위·조건은 없다 | EI5 | UiToolkit CU1, SL 10.1절 |
| SE-R7 | 변경 통지(CU5): native 필드의 `Changed`, 계산 속성(getter·setter 쌍) | 일부 | native 필드의 `Changed`는 있다 — [변경 통지](ChangeNotification.ko.md) CN1a–CN4(`Notify` 지정자·구독 API·생성 setter·편집 진입점·schema `changed`, engine-runtime af1e62454). 계산 속성(getter·setter 쌍의 schema 칸)은 EI1d | EI3 | UiToolkit CU5, SL 5.3·10.2절 |
| SE-R8 | 안정 ID 공유: Sparks 컴파일러를 `.rocksids.json`의 두 번째 발급자로 인정(모듈 경로 이름 키, subobject·function·rpc kind) | 파서 확장 완료(LC4d) | `StableIdManifest.cs`가 `subobject`·`function`·`rpc`·`enumCase` kind와 Sparks 이름 키 `<패키지>/<경로>.<선언>[.<멤버>]`(handler `on(<경로>)`)를 받는다(시험 `StableIds.SparksNamesAndKinds`). 컴파일러는 manifest를 읽어 발급 대기 목록·S1005를 내고, 발급(GUID 쓰기)은 CLI `sparks ids`(LC8)가 한다. 컴파일러는 푼 ID를 bytecode에 싣는다(형식 8·9 — CLAS 클래스·필드 ID·기반·대상 TypeId, REFS 엔진 선언 ID — [ScriptRuntime](ScriptRuntime/README.ko.md) EI2a·EI2c1·EI2d2a) | EI2(엔진 타입과 공유) | SL 12.2절, SparksBytecode 6.1절 |
| SE-R9 | 엔진 공통 진단 코드 등록부(S·RMC·UI 코드 대역) | 있음(문서) | CompilerDiagnostics "진단 코드 등록부" 절(LC0에서 추가) | — | SL 8.1절 |

SE-R8의 파서 확장(새 kind와 Sparks 이름 키)은 LC4d에서 함께 했다. 이제 Sparks 패키지 ID manifest를 저장소에 둘 수 있다(CI의 `ids merge-check`가 받는다 — 저장소 전체에서 ID·이름이 겹치지 않아야 한다).

### 2.2 Core·ObjectRuntime

| ID | 요구 | 상태 | 확인 근거 | 단계 | 정본 |
|---|---|---|---|---|---|
| SE-C1 | Delegate C1: 생존 판정을 밖에서 주는 회수 가능 대상(객체 handle의 generation) | 있음 | lambda 호출 대상의 `bool IsAlive() const noexcept`가 생존 판정이다(`detail::DelegateCallableHasLiveness` — `IsBound`·`ExecuteIfBound`·정리가 본다, `Core/Delegate.h` — EV1b 26645a118, [이벤트 리플렉션](EventReflection.ko.md) ED7) | EI3 | SL 5.5절 |
| SE-C2 | Delegate C2: `TryAdd`의 상한 compact(항목 수가 직전 compact 뒤 남은 수 L의 두 배 + 8에 닿으면 정리 — 메모리 ≤ 2L + 8, 분할 상환 O(1)) | 있음 | `MulticastDelegate::TryAdd`·`MulticastCompactSlack`(EV0 ea1fe75b9, 시험 `MulticastDelegate_TryAddBoundsDeadEntries`) | EI3 | SL 5.5절 |
| SE-C3 | Delegate C3: 단일 pass compact | 있음 | `Compact()` — 순서 보존 안정 분할 뒤 죽은 묶음을 뒤에서 해제, 재진입한 제거가 있을 때만 한 번 더(EV0, 시험 `CompactKeepsOrder`·`CompactAllowsReentrantTargets`) | EI3 | SL 5.5절 |
| SE-C4 | Delegate C4: `CompactDead`·`Stats` | 있음 | `CompactDead()`(해제 수)·`Stats()`(`MulticastDelegateStats`, EV0) | EI3 | SL 5.5절 |
| SE-C5 | NamePool 검색 전용 `TryFind` | 있음 | `Core/Text/NamePool.h` | — | SL 9.5절 |
| SE-O1 | 객체 회수 전 정확히 1회 실행되는 cleanup hook | 있음 | [회수 관찰자](ReclaimObserver.ko.md) RO1 — `Object/ReclaimObserver.h`, `ObjectRegistry::SetReclaimObserver`·`WatchReclaim`·`UnwatchReclaim`(표지한 객체만 회수 직전 1회) | EI2 | SL 5.1절, ReclaimObserver |
| SE-O2 | 타입 revision: 같은 TypeId 아래 revision 공존, instance별 revision, 경계에서 교체, 마지막 lease 반환 때 retire | 있음 | [타입 revision](TypeRevision.ko.md) TR1·TR2(2026-12-02): `TypeRegistry::RegisterRevision`·`CollectRetired`, `ObjectRegistry::ReplaceRevision`, GC 타입 항목 공유. host 연결(TR3 — reload 경계 적용·undo 정리·교체 알림)은 EI2·EI6 — reload 경계 적용(revision 등록·객체 교체·옛 기록 회수)은 EI6b1(2026-12-14), undo 정리·교체 알림은 EI6f | EI2(등록)·EI6(reload) | RuntimeClassMetadata, SL 12.4절 |
| SE-O3 | 스크립트 클래스의 런타임 타입 등록: 런타임에 만든 TypeSchema, 필드 저장소가 객체 밖(VM instance 저장소)인 필드의 접근 경로, 기본값 레코드 합성 | 있음 | 런타임 `Register` API는 있다. `RuntimeFieldOps`의 `read`·`writeStaged`는 필드별 문맥 인자가 없는 함수 포인터라 객체 밖 저장소를 가리킬 수 없다(`Object/RuntimeTypeOps.h`). [객체 밖 필드 저장소](ExternalFieldStorage.ko.md) XF1–XF4 구현(2026-12-02): `RuntimeFieldOps::external`·instance hook·값 단위 dispatcher·경로·분리·붙이기·`detail::MakeExternalFieldOps`·레코드(`ExternalDefaults`). host 등록은 [ScriptRuntime](ScriptRuntime/README.ko.md) EI2d2b·EI2d3(2026-12-04 — `ScriptRuntime::RegisterClasses`, 초기값 캡처, 등록 탐침 레코드 대조). 여러 Registry가 공유하는 등록(편집기·Tryout)은 EI3·EI6 | EI2 | RuntimeClassMetadata, SL 10.1절 |
| SE-O4 | 약한 객체 참조 이름 `WeakObjectRef` | 있음 | 커밋 `e0e78953` | — | SL SD23 |
| SE-C6 | lane 사이 해제용 `IntrusiveMpscQueue`(실패하지 않는 되돌림) | 있음 | `Core/Containers/IntrusiveMpscQueue.h`(시험 `ConcurrentContainerTests`) | EI7 | Synchronization 12.2절, SL 9.4절 |

### 2.3 World

| ID | 요구 | 상태 | 확인 근거 | 단계 | 정본 |
|---|---|---|---|---|---|
| SE-W1 | 스크립트 단계 hook: 입력 batch·재개·reload 경계를 실행할 프레임 지점 | 일부 | `WorldSubsystem`(`World/World.h`)에 `OnTick`·`IsTickable`·`TickWhenPaused`가 생겼다. 입력 batch·재개·reload 경계를 둘 프레임 지점은 없다 — `TickPhase`는 PrePhysics·Physics·PostPhysics·LateUpdate·PreRender 그대로 | EI3 | EngineRuntime 8절, SL 5.4절 |
| SE-W2 | Component용 시작 준비 hook(`IsReadyToStart`) | 있음 | `World/Component.h`의 `virtual bool IsReadyToStart()`(EngineRuntime 17.4절 ERD18) | EI3 | EngineRuntime 7.2절, SL SD24 |
| SE-W3 | 파괴·활성 전환 bridge 큐 계약, 격리 bridge 계약, 프레임 끝 정리 반복 상한 | 없음(문서) | EngineRuntime 7절에 아직 없다 | EI3 | EngineRuntime 7.4절, SL SD25·8.3절 |
| SE-W4 | `ScriptableComponent`, `WorldService` 호스트(World마다 하나인 subsystem), `LevelScript` 타입 | 없음 | World 공개 헤더에 없다 | EI3 | SL 3.4절, LevelScript |
| SE-W5 | 시작 뒤 Tick 설정 변경(reload 때 `TickSettings` 재등록) | 일부 | `Actor::SetTickEnabled`는 있다. 설정은 `OnStart` 때 한 번 등록한다 | EI6 | SL 12.4절 |
| SE-W6 | UI 시계(`Clock.UI`) | 있음 | UI 시계는 World `GameClock`의 unscaled 시간이다(`UnscaledTimeSeconds()` — pause·배율 무관, ScriptRuntime 22장 26.2절 e-D5). 별도 타입은 두지 않는다 | EI5 | SL 6.1절 |
| SE-W7 | 스트리밍 셀, `Teleport`의 prefetch, data layer, 셀 사이 영속 Actor 참조(SoftEntityId) | 있음 | [WorldStreaming](WorldStreaming/README.ko.md) — 완료 질의 4.7절, 층 4.4.4절, 셀 사이 참조 4.8절(WS1–WS7 구현) | EI4 | WorldStreaming, SL 7.6절 |
| SE-W8 | 이벤트 slot 표: 이벤트 필드가 없는 확장 이벤트·native `Changed`·World 이벤트·Actor 물리 이벤트를 발행자 객체에 지연 할당해 저장 | 일부 | 표 자체와 native `Changed` 몫은 있다([변경 통지](ChangeNotification.ko.md) CN-D4 — CN1a, 객체별 지연 구독 상태). 확장·World·물리 이벤트 칸은 EI3 | EI3 | SL 5.5절 |

### 2.4 에셋·Prefab

| ID | 요구 | 상태 | 확인 근거 | 단계 | 정본 |
|---|---|---|---|---|---|
| SE-A1 | 로드 요청·lease API(LoadTicket·AssetLease 대응)와 준비 mask | 있음 | `AssetRuntime/AssetManager.h`의 `LoadTicket`·`AssetLease`·`ReadyMask`(AssetManager 단계) | EI4 | AssetSystem, SL 7절 |
| SE-A2 | 클래스 기본값 레코드와 그 참조 의존 수집 | 있음 | 기본값 레코드(`ObjectSerialization/ClassDefaults.h`·`Object/ClassDefaults.h` — 에셋 A5a)가 non-null Soft 참조를 목록으로 받고(`ClassDefaults::SoftReferences`), 저장은 생략 전 encode가 의존을 모으며 로드 대조는 파일 값에 덮이지 않은 레코드 Soft를 더한다(ScriptRuntime 29.29절). 강한·weak는 null만 | EI4 | RuntimeClassMetadata, SL 7.2절 |
| SE-A3 | Prefab PF1(클래스 원형·default subobject), instancing, `World.Spawn(prefab, at)` | 있음 | PF1(클래스 원형·선언 subobject·subobject 기본값 레코드)·원형 에셋(PF2)·실행 중 생성(PF3 — `Prefab/PrefabSpawn.h` `SpawnPrefab(PrefabWorld&, const AssetLease&, params)`)이 있다. 스크립트 `World.Spawn`은 EI4b([ScriptRuntime](ScriptRuntime/25-EI4-Plan.ko.md) 29절) | EI4·EI6 | Prefab, SL 4.5·7.6절 |
| SE-A4 | 쿡: `.sparkc`의 패키지 포함, 하드 의존 예산, 소프트 대상 chunk 배정 | 됨(SparksRelease 4절. chunk 배정은 에셋 시스템에 chunk가 생긴 뒤) | — | EI9 | SL 12.3절 |
| SE-A5 | 에셋 사전(`Asset(...)` 리터럴 대조), `DataAsset`, 데이터 테이블(`Row<T>`·`@tableRow`) | 없음 | 해당 타입·사전이 코드에 없다 | EI4 | SL 3.5·15절 |

### 2.5 게임 시스템

| ID | 요구 | 상태 | 확인 근거 | 단계 | 정본 |
|---|---|---|---|---|---|
| SE-G1 | 입력 action과 phase 이벤트(Started·Triggered·Ongoing·Completed·Cancelled), action 사전 | 일부 | `InputActions` 모듈(IA1–IA5)에 phase 이벤트 다섯(`InputActions/ActionEvent.h` — Triggered·Started·Ongoing·Canceled·Completed)과 바인딩이 있다. 컴파일러용 action 사전 내보내기는 없다 | EI5 | 입력 상세안 21절, SL 10.4절 |
| SE-G2 | Tag 사전과 `TagSet` | 없음 | Core·Engine 공개 헤더에 없다 | EI5 | SL 3.5절 |
| SE-G3 | 지역화 `Text`와 catalog, `Loc` 리터럴의 컴파일 시 대조 | 컴파일러 끝 | `Loc`이 원문을 코드에 가져 catalog 사전 내보내기는 필요 없다(현지화 LD6·13장). 컴파일러는 현지화 서식 파서로 원문·인자를 대조한다(EI5b1). 실행 연결은 EI5b2–b4 | EI5 | SL 3.5절 |
| SE-G4 | CVar 사전 내보내기와 스크립트 읽기 | 일부 | `Config` 모듈에 CVar 구현은 있다. 스크립트 노출은 함수 리플렉션 뒤(CVR8) | EI5 | CVarSystem 14.5절, SL 10.4절 |
| SE-G5 | 물리 이벤트·`PrimitiveComponent`·`HitResult`·질의 | 일부 | 접촉 이벤트는 EI3f f3에서 끝났다. 장면 질의 `World/Physics/WorldCollision.h`가 있고 `World.Physics.Raycast`·`OverlapSphere`가 묶였다(ScriptRuntime 27장 31.3·31.5절) | EI5 | SL 10.4절, LevelScript 4절 |
| SE-G6 | UI `WidgetController`·WidgetAsset schema | 설계만 | UiToolkit | EI5 | SL 10.4절 |
| SE-G7 | 유지 자원을 돌려주는 API(오디오 반복·입력 context·시퀀서 등) | 설계만 | 오디오는 [오디오 시스템](AudioSystem/03-Design/03.17-Sparks.ko.md) 3.17절이 정했다: `StartLoop`의 `LoopHandle?` null은 재생 자리를 얻지 못함, 서버·`--no-sound`는 `Ignored` 상태의 유효 핸들, 스키마에 `World.Audio.Play2D` 추가(AU3b). 입력 context·시퀀서는 해당 모듈이 없다 | EI5 | SL 7.1절 |
| SE-G8 | 네트워크 복제·RPC | 없음 | 설계는 [게임 네트워킹](GameNetworking/README.ko.md)(실행부 `ScriptNet`은 NW15). 코드는 없다 | EI7 | SL 14절 |
| SE-G9 | 세이브게임 저장 경로 | 일부 | `SaveGame` 필드만 고르는 저장 필터는 있다(`Object/FieldCodecPolicy.h`의 `includeFlags`). 세이브 슬롯·파일(SV1)과 객체 저장(SV2)은 `SaveGame` 모듈에 만들고, 엔진 서브시스템(SV3)·Sparks `Saves`(SV4)·World 상태(SV5)는 아직 없다 | EI7 | [SaveGame](SaveGame.ko.md), SL 15절 |
| SE-G10 | Tryout(편집기 내 실행) session과 편집기 Undo transaction | 없음 | — | EI6 | 전체 계획 22절 |
| SE-G11 | `PlaySession`·`Session.Travel`·`Connection` | 없음 | 코드에 없다 | EI5·EI7 | 전체 계획 20.4·22.6절, SL 3.4·7.6절 |
| SE-G12 | 게임 프레임 타입 `Pawn`·`Character` | 일부 | `Gameplay/Pawn.h`(와 `Controller`·`PlayerController`·`GameState`)는 있다. `Character`는 없다 | EI5 | EngineRuntime 2절 |
| SE-G13 | 대형 월드 좌표 타입 `WorldPosition` | 없음 | Core·Engine에 타입이 없다 | EI5 | SL 4.2절 |

### 2.6 빌드·도구·플랫폼

| ID | 요구 | 상태 | 확인 근거 | 단계 | 정본 |
|---|---|---|---|---|---|
| SE-B1 | Rocks.Build의 Sparks compile action(저장 시 reload 경로, 증분) | 설계 | `Programs/Rocks.Build`에 Sparks 항목이 없다 — 설계 [ScriptRuntime](ScriptRuntime/33-EI6d.ko.md) 32.83절(EI6d1–d3) | EI6 | SL SD6·12.3절 |
| SE-B2 | AOT 생성 C++의 빌드 편입(빌드한 생성기를 돌려 그 출력을 컴파일하는 action) | 일부 | FP 강제는 이미 있다(`Rocks.Build/ActionGraph.cs`: 전 모듈 `-ffp-contract=off`, 모듈별 FP 인자 거부). 생성 C++ 편입은 없다 — action 종류가 Compile·Pch·Archive·Link·Copy뿐이다 | EI8 | SL 12.5절 |
| SE-B3 | 플랫폼 간 비트가 같은 초월 함수(라디안 Sin·Cos·Tan·Asin·Acos·Atan·Atan2·Exp·Ln) | 일부 | `DeterministicMath`의 초월 함수는 `SinPi`·`CosPi`·`Exp2`·`Log2`·`Pow`다. 라디안 삼각함수·역삼각함수·`Exp`·`Ln`은 없다 | EI7 | SL 6.3절 |
| SE-B4 | 명령줄 파서(AppInfoCommandLine) | 설계만 | CLI는 `Core/Commandlet` registry로 시작한다 | — | AppInfoCommandLine |
| SE-B5 | JSON5 2단계(`.json5` 파일 이름 규칙) | 일부 | reader는 있다(`Core/Text/Json.h`의 Json5 문법) | — | SL 3.4절 |
| SE-B6 | 외부 모듈 서명 봉투 | 됨(SparksRelease 7.2절) | — | EI9 | ContentSigning, SL 12.7절 |
| SE-B7 | 표준 입출력 API: 이진 표준 입력 읽기와 표준 출력 쓰기(CLI 출력, 언어 서버의 stdio 통신) | 완료(2026-11-23, LC8a) | `Platform/StandardStream.h` — `WriteStandardStream`·`ReadStandardInput`(Windows 콘솔은 UTF-16, pipe·파일은 byte 그대로, CRT stdio 없음 — SparksTools T2). 시험 `StandardStream_PipesPassBytesUnchanged`(process probe `platform-cat`). Commandlet의 전용 구현은 이 API로 옮길 수 있다(그 프로그램의 일) | **LC8** | SL 13절 |
| SE-B8 | Trace 채널 `script` 등록 | 일부 | `TraceCapture` 모듈은 있다 | EI3 | TraceSystem, SL 11절 |
| SE-B9 | target 정책 상수 `ScriptEval`·`ExternalModules`·`ScriptingBackend`·`AotOptimization` | 앞의 둘 됨(SparksRelease 6절) | 뒤의 둘은 AOT(EI8)와 함께 | EI8·EI9 | SL 12.5·12.6절 |
| SE-B10 | 디버거(DAP) 전송: 소켓과 VM 디버거 연결 | 없음 | `PlatformBase` 공개 헤더에 소켓이 없다 | EI7 | SL 13절 |
| SE-B11 | (선택) Sparks 전용 시험 실행 파일 | 없음 | Engine 층 시험은 EngineTests에만 들어가고(Graphics·Vulkan까지 링크) CI는 Foundation·Commandlet만 돌린다 | — | UnityBuildPch·빌드 규칙 |

LC8 도구가 연동 때 더할 것(작업 공간 설정 파일, headless World fixture host, 리터럴 인자 자동완성, schema `doc`의 hover 표시)은 [SparksTools](SparksTools/09-Deferred.ko.md) 13절에 모았다. 필요한 엔진 항목은 SE-A5·SE-G2(사전)와 EI1(schema 생성)이다. SE-B7은 Commandlet의 표준 출력 구현을 PlatformBase로 올리고 표준 입력 읽기를 더하는 작업이다. SE-B3이 없는 동안 `Math.Sin` 등은 Core의 플랫폼 수학 함수를 부른다. VM과 AOT는 같은 함수를 부르므로 backend 사이 결과는 같고, 플랫폼 사이 비트 동일성만 보장하지 않는다.

## 3. 연동 단계

연동 단계는 순서가 아니라 묶음이다. 필요한 항목이 모두 "있음"이 된 단계부터 더한다. 게임 시스템(EI5)은 시스템마다 따로 더한다.

| 단계 | 내용 | 필요한 항목 | 먼저 끝나야 하는 언어 코어 |
|---|---|---|---|
| EI1 binding 생성 | 실제 엔진 선언에서 `.sparkbind.json`을 생성하고 컴파일러가 실제 엔진 API로 타입을 검사한다 | SE-R1·R2·R3·R4 | LC2 |
| EI2 ScriptRuntime | 모듈 `ScriptRuntime`(ObjectRuntime 위의 host 구현): Ref bank와 객체 handle 연결, native call thunk, Sparks 클래스의 타입 등록 — 설계 [ScriptRuntime](ScriptRuntime/README.ko.md)(EI2a–EI2d3 구현 2026-12-04, 남은 것 EI2f 값 확장·EI2g 런타임 노출 표지, 공유 등록은 EI3·EI6) | SE-R1·R5·R8, SE-O1·O2(등록)·O3 | LC5 |
| EI3 World bridge | `ScriptableComponent`, 수명 hook, 스크립트 단계, 이벤트 연결, 파괴·활성 지연, 격리 | SE-R2·R7, SE-C1–C4, SE-W1–W4·W8, SE-B8 | LC6 |
| EI4 에셋·생성 | `Load`·`LoadAll`, 하드·소프트 참조, `World.Spawn(prefab, at)`, 데이터 에셋·테이블, 스트리밍 | SE-A1·A2·A3·A5, SE-W7 | LC6 |
| EI5 게임 시스템 | 입력·Tag·`Loc`·CVar·물리·UI·오디오·게임 프레임 | 시스템별로 SE-G1–G7·G11–G13, SE-R6, SE-W6 | LC6 |
| EI6 편집기 핫 리로드 | 저장 → compile action → 실행 중 World 적용, R3 instance 재생성 — 계획 [ScriptRuntime](ScriptRuntime/28-EI6-Plan.ko.md) 32절(EI6a–f) — EI6a R1 본문 교체 구현(32.5·32.6절, 2026-12-14), EI6b1 R2 핵심 구현(32.8절, 2026-12-14), EI6b2 hook·`@tick` 변경 구현(32.10절, 2026-12-14), EI6b3 노출 이벤트 변경 구현(32.12절, 2026-12-14), EI6b4a Core enum·struct revision 구현(32.14절, 2026-12-14), EI6b4b1 정확한 되돌리기 구현(32.16절, 2026-12-15), EI6b4b2 선언 enum·struct 교체 구현(32.17절, 2026-12-15), EI6b4c1 VM 단일 값 변환 구현(32.19절, 2026-12-15), EI6b4c2 컨테이너 값 변환 구현(32.21절, 2026-12-15), EI6b5 공유 등록 R2 구현(32.23–32.25절 — `ScriptTypeShare::ReloadModules`, 2026-12-15) | SE-B1, SE-O2(reload), SE-A3, SE-W5, SE-G10 | LC7 |
| EI7 네트워크·저장·결정성·디버거 | `@net`·RPC·R4, `@save`, `@deterministic`, 디버거(DAP) | SE-G8·G9·G11, SE-B3·B10, SE-C6 | LC6·LC7 |
| EI8 AOT 빌드 편입 | 생성 C++을 target 빌드에 넣는다 | SE-B2·B9 | LC9 |
| EI9 출시 | 쿡·서명·eval 정책 | SE-A4, SE-B6·B9 | LC4 |
| EI10 native 재정의·interface 구현 | C++ 가상 함수의 Sparks 재정의 dispatch(함수 리플렉션 [FR3](FunctionReflection.ko.md) `ScriptOverridable` — 동기 호출·반환, bool 반환은 FD13대로 `Result<bool>`)와 Sparks class의 엔진 interface 구현(인터페이스 리플렉션 [IF3](InterfaceReflection.ko.md) `ScriptImplemented`). World 밖(에셋 범위) 객체의 Sparks instance 경계도 이 단계가 정한다. 착수는 EI6(f까지) 다음, EI7 전이다(2026-12-15 — AI7 스크립트 노드 AiRuntime AID63가 기다린다). 계획 [ScriptRuntime](ScriptRuntime/40-EI10-Plan.ko.md) 33절(EI10a–f, 2026-12-17). **끝**(2026-12-18): EI10a–f와 AI7 선행 S1–S3(World 범위 스크립트 객체 만들기·파괴·대기 중 비동기 취소 — 33.12절). 에셋 범위에는 Sparks 객체가 없고 `ClassRef`(Sparks 클래스 TypeId)와 `PropertyBag`(필드 값)을 저장해 World 범위에서 만든다(e10-D14 — 시험 33.13절) | FR1, IF1·IF2, SE-O3 | LC6 |

## 4. 개정 기록

- 개정 1(2026-11-20): 첫 목록. SL 초안 1.3의 17.2절에 있던 코드 쪽 후속 항목을 옮기고 현재 상태를 코드로 확인하였다. 리뷰어 1명이 상태 표기와 "언어 코어에 밖의 선행이 없다"는 주장을 코드와 대조하였다(상태 정정 8건, 항목 추가 9건, LC4의 ID manifest와 LC8의 표준 출력 반영). 리뷰어가 확인하지 못한 것: macOS·Android backend 세부, 로그 카테고리의 실행 중 등록 가능 여부.
- 개정 2(2026-11-22): SE-G7에 오디오 설계([오디오 시스템](AudioSystem/03-Design/03.17-Sparks.ko.md) 3.17절)를 반영했다.
- 개정 3(2026-11-25): LC9(AOT)를 미룬다는 사용자 결정(SL SD77)을 머리말에 반영했다. EI8은 그대로 LC9 뒤다.
- 개정 4(2026-11-26): LC8 묶음 끝 리뷰 — 2.6절 아래에 도구 쪽 연동 항목 안내(SparksTools 13절)를 더했다.
- 개정 5(2026-11-26): LC8 뒤 상태 재확인(`e8b36b31`) — 있음 SE-C6·W2·A1, 일부 SE-W1·A2·G1·G5·G12. 착수 가능한 연동 단계는 아직 없다: 모든 단계가 binding(EI1 — SE-R1–R4, 넷 다 없음) 위에 선다.
- 개정 6(2026-11-26): SE-R3·R4 정본에 EI1 설계 [SparksBinding](SparksBinding.ko.md)(노출 opt-in — 지정자 이름 `ScriptType`·`ScriptReadOnly` 등)을 걸었다.
- 개정 7(2026-11-26): EI1a 구현 — SE-R3·R4를 일부로(타입·필드·enum 지정자와 schema 생성, 함수·이벤트는 EI1b·EI1c).
- 개정 8(2026-11-26): CU2 FR1 구현으로 SE-R1을 있음으로, EI1b(함수 노출 지정자·schema `functions`)를 SE-R3에 적었다.
- 개정 10(2026-12-04): EI2(ScriptRuntime EI2a–EI2d3) 끝을 반영 — SE-O3에 host 등록, SE-R3에 파괴 지연 건너뛰기 host API, SE-R8에 bytecode의 ID(형식 8·9), EI2 행에 남은 것(EI2f·EI2g·공유 등록 — EI3·EI6).
- 개정 17(2026-12-22): 게임 네트워킹 스펙이 나와 SE-G8의 정본을 걸었다. 언어 쪽 반영은 SL 14장 개정(SD79–SD87), EI7의 하위 단계는 SL §14.9다(EI7a — 컴파일러 진단 — 은 아래 표의 선행 없이 할 수 있다).
- 개정 17(2026-12-22): SE-G9의 설계 정본을 [SaveGame](SaveGame.ko.md)으로 정하고 상태를 단계(SV1–SV5)별로 적었다.
- 개정 16(2026-12-18): EI10 끝(ScriptRuntime EI10a–f·S1–S3, 33.6–33.13절) — SE-R1의 재정의(FR3)·SE-R5의 IF3을 있음으로, SE-R4에 `overridable` 출력(EI10a), EI10 행에 에셋 범위 경계(e10-D14 — 에셋은 `ClassRef`·`PropertyBag`만 저장, Sparks 객체는 World 범위 생성).
- 개정 15(2026-12-15): EI10(native 재정의 FR3·interface 구현 IF3)을 연동 단계에 더했다 — EI6 다음·EI7 전, AiRuntime AI7(AID63) 요청.
- 개정 14(2026-12-14): SE-A2를 있음으로 — 레코드 non-null Soft 목록과 로드 대조([ScriptRuntime](ScriptRuntime/25-EI4-Plan.ko.md) 29.29절).
- 개정 13(2026-12-12): SE-A3을 있음으로(Prefab PF2·PF3). EI4는 하위 단계로 나눠 선행이 있는 것(EI4a 로드·EI4b 생성·EI4c 하드 참조)부터 한다 — [ScriptRuntime](ScriptRuntime/25-EI4-Plan.ko.md) 29절. SE-A5·W7은 그대로 없음이다.
- 개정 12(2026-12-11): SE-W6을 있음으로 — UI 시계는 World `GameClock`의 unscaled 시간으로 정했다(ScriptRuntime 22장 26.2절 e-D5).
- 개정 11(2026-12-08): EI3c 확인 — SE-C1–C4를 있음으로(EV0·EV1b가 먼저 구현). SE-C2의 상한 문구를 구현 규칙(항목 수 ≥ 2L + 8에서 정리)으로 고쳤다 — 생존을 밖에서 판정하면 죽은 수는 훑지 않고 알 수 없으므로 상한은 항목 수에 건다.
- 개정 9(2026-12-01): 상태 재확인(`9be53d77e`) — EI1b·EI1c·CU5(CN1a–CN4) 끝을 반영해 SE-R3·R4의 함수·이벤트·`changed`를 있음으로, SE-R7·W8을 일부로(native `Changed` 있음, 계산 속성은 EI1d·확장 이벤트 칸은 EI3), SE-A3을 일부로(Prefab PF1 있음, PF2·PF3 없음). 머리말 개정 번호를 기록과 맞췄다.
