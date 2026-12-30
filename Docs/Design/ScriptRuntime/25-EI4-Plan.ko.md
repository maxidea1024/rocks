# ScriptRuntime 설계 — EI4 에셋·생성

## 29. 계획(EI4 — 개정 191, EI4a 상세 192, EI4a1 구현 193 … EI4a3c2 구현 204, EI4b 상세 205 … EI4b2 구현 207, EI4b3 상세 208·구현 209, EI4b4 상세 210·구현 211, EI4b5 상세 212·구현 213, EI4c 상세 214, EI4c1 구현 215, EI4c2 구현 216, EI4c3 상세 217·구현 218, EI4c4 상세 219·구현 220, EI4c5 상세 221·c5a 구현 222·c5b 구현 223)

[연동 목록](../SparksEngineIntegration.ko.md) 3절의 EI4는 에셋 로드와 생성을 스크립트에 잇는 묶음이다: `Load`·`LoadAll`, 하드·소프트 참조, `World.Spawn(prefab, at)`, 데이터 에셋·테이블, 스트리밍(SE-A1·A2·A3·A5, SE-W7). 연동 단계는 순서가 아니라 묶음이므로 엔진 쪽 선행이 갖춰진 하위 단계부터 더한다. EI5가 EI4로 넘긴 것도 여기서 맡는다:

- EI5g4b `Class<T>.Create()`(23장 27.9절 g4b-D1 — 소유·수명 규칙을 `World.Spawn`과 함께 정한다).
- EI5g4c2 값으로 고른 클래스의 `World.Spawn`(27.9절 g4c-D1).
- 비 Optional `Soft<T>` 필드와 그 기본값 `Asset(...)` 리터럴(17장 21절 — 07장 f8a).
- `Asset`·`Row` 컴파일 사전(24장 28절 h-D5 — 같은 사전 파일의 새 절).
- EI5c4b 문맥 `Input`·입력 context 유지 자원(20장 24.11절 c4-D3 — 유지 자원 host와 `Asset(...)`이 먼저다).
- EI5f 오디오(23장 27.1절 — `SoundAsset` 하드 참조 값이 먼저다).

### 29.1 지금 상태(2026-12-12 코드 확인)

- **컴파일러·VM(LC6d5 — SparksRuntime 2.6절):**
  - `X.Load()`는 VM 언어 함수 `Soft.Load`(`zs2>x`)다. VM이 `VmHost::StartLoad(assetLo, assetHi)`로 요청 handle(`LoadRequest<T>` — Ref, 유지 자원)을 받는다.
  - `await req`는 `WatchLoad`로 요청 대기를 만든다. host가 `VmSession::CompleteLoad(request, value, error)`로 끝내면 다음 가변 재개 단계에 `Result<T>`를 쓴다. 요청 handle의 관심 반환은 `ReleaseHeld`다.
  - 결과 `T`의 값은 "0이 아닌 객체 handle"(Ref 1 slot)이고, host가 정하는 약속이다.
  - `StartLoad`는 asset id만 받는다. `T`(기대 타입)는 host에 가지 않는다.
  - `Assets.LoadAll<T>`·`Assets.Find<T>`·`LoadRequest.Progress`·`Class.Create`는 host가 묶는 언어 함수(`VmLibrary::Deferred`)이고 지금은 묶이지 않는다(링크 거부).
  - `World.Spawn`은 prelude에 없다. schema 함수(`effects`의 `spawn` — SL 3.13절)로 노출할 자리다.
- **host(ScriptRuntime):**
  - `StartLoad`는 0(계약 위반), `WatchLoad`는 `NotRequest`, `ReleaseHeld`는 아무것도 하지 않는다(`ScriptHost.cpp`).
  - host 값(`ScriptHostValueKind` — InputAction·CVar)은 상위 bit 표지·종류·번호로 된 Ref 값이다. 살아 있음은 종류별 조회 함수가 답한다(`RegisterHostValueKind`).
  - `Soft<T>` 값은 Scalar 2 slot `[AssetLo, AssetHi]`(`?`면 앞에 있음 표지)다. 엔진 `SoftObjectReference` 필드·인자·반환과 오간다(EI2f3·EI2g). 노출 Soft의 대상은 `rocks::Asset` 파생 ScriptType이다(시험 `asset_fixture::ScriptPack`).
- **엔진:**
  - SE-A1 있음: `AssetManager`의 `RequestAsset`·`OnReady`(Game lane callback — `Pump` 안)·`LoadTicket`·`AssetLease`·`DuplicateLease`·`AcquireResidentLease`·`ReadyMask`·`CancelToken`. `AssetRequest::expectedType`이 다르면 `TypeMismatch`다. 에셋 객체는 World와 다른 Registry(`AssetManager::Registry()`)에 있고 `With(lease, fn)` 안에서 읽는다.
  - 경로 조회 `AssetLoader::FindByPath(path)`가 있다(`Assets.Find`·런타임 `Asset(...)`의 바탕).
  - SE-A3 있음: Prefab 런타임 생성 `SpawnPrefab(PrefabWorld&, const AssetLease&, params)`·`SpawnPrefabBatch`(Prefab PF3 이후 — `Prefab/PrefabSpawn.h`). 클래스 생성은 `World::SpawnActorDeferred(TypeId, params)`다.
  - SE-A2 일부: 클래스 기본값 레코드는 있으나 레코드의 객체 참조는 null만 받는다(참조 의존 수집 없음).
  - SE-A5 없음: `DataAsset`·데이터 테이블 타입이 코드에 없다.
  - SE-W7 없음: 스트리밍 셀·`SoftEntityId` 런타임 해석·data layer가 World 공개 헤더에 없다(`SoftEntityId`는 편집기 Prefab·레벨 편집에만 있다).

### 29.2 하위 단계(EI4-D1)

| 하위 단계 | 내용 | 엔진 쪽 선행 |
|---|---|---|
| EI4a | 로드: 에셋 값(host 값 `Asset`)과 상주 유지(EI4-D3·D4), `Soft.Load`의 host 구현(`StartLoad`·`WatchLoad`·완료·관심 반환), 기대 타입 검사(EI4-D5), `Assets.LoadAll`·`LoadRequest.Progress`, `Assets.Find`·`Soft<T>`의 런타임 `Asset(...)`, instance당 진행 중 로드 상한(admission) | SE-A1(있음) |
| EI4b | 생성: `World.Spawn(prefab, at)`(상주 prefab — 에셋 값), 값으로 고른 클래스의 `World.Spawn`(g4c2), `Class.Create`의 소유·수명(g4b), Spawn 안 Awake·Enable의 VM 중첩 진입(EI3 11장 14절에서 넘긴 결정), Spawn 상한(SL 8.4절 — 조각 1,024·단계 8,192) | SE-A3(있음) |
| EI4c | 하드 참조: Sparks 필드의 에셋 타입 `T`(instance가 lease를 쥔다), 비 Optional `Soft<T>`와 `Asset(...)` 기본값, 클래스 기본값 레코드의 참조 의존 수집, `Asset` 컴파일 사전(사전 파일의 `assets` 절) | SE-A2(엔진 쪽 보강을 이 단계에서 한다) |
| EI4d | 데이터 에셋·테이블: `DataAsset` 멤버 읽기, `Row<T>`·`@tableRow`, `Row` 컴파일 사전 | SE-A5(없음 — 엔진 설계 대기) |
| EI4e | 스트리밍: `Teleport` prefetch, 다른 셀 Actor 참조(SoftEntityId 해석), data layer(full) | SE-W7(없음 — 엔진 설계 대기) |

- 순서: EI4a → EI4b → EI4c. EI4c가 끝나면 EI5c4b와 EI5f(오디오 세션의 AU3b가 있으면)를 한다. EI4d·EI4e는 엔진 쪽 선행이 생길 때까지 미룬다.
- 하위 단계마다 상세(절)를 먼저 쓰고 구현한다. 이 계획의 결정은 상세에서 구체화한다.

### 29.3 결정

- **EI4-D2 bridge 모듈:** 에셋 로드는 새 모듈 `ScriptAssets`(ScriptRuntime·AssetRuntime 의존)에 둔다. EI3 11장 14절의 기능 bridge 방침(다른 모듈 의존을 더하는 bridge는 `Script<기능>` 모듈)을 따른다. ScriptRuntime은 AssetRuntime을 모른다: ScriptHost에 로드 공급자 자리(함수 묶음 등록 — host 값 종류 등록과 같은 모양)를 두고 `ScriptAssets`가 채운다. 생성(EI4b)의 모듈은 EI4b 상세에서 정한다(World·Prefab 의존).
- **EI4-D3 에셋 값은 host 값이다:** 로드 결과 `T`(에셋 객체)는 World Registry의 handle이 아니다(에셋 객체는 AssetManager Registry에 있다 — 같은 handle 공간에 섞으면 `IsAlive`·관찰 규칙이 다른 Registry를 가리킨다). 그래서 새 host 값 종류 `Asset`으로 둔다.
  - 번호는 `ScriptAssets`의 에셋 표 칸(칸 번호와 세대)이다. 칸은 lease 하나를 쥐고, 같은 AssetId는 칸 하나다(같은 에셋의 값이 `==`로 같다).
  - 살아 있음은 칸이 그 세대로 쥐고 있는지다(회수된 칸의 낡은 값은 죽은 값 — 관찰은 다른 host 값과 같다).
- **EI4-D4 상주 유지는 표시 회수다:** SL 7.2절의 "보관하는 동안 상주를 유지한다"를 VM 값의 도달 여부로 정한다. VM Ref 값은 참조 계수 없이 복사되므로(레지스터·필드·컨테이너·대기 항목), 칸을 언제 놓을지는 VM 상태를 훑어야 안다.
  - VM은 session의 모든 Ref 값(instance 필드, 버퍼 안 원소·멤버, 정지 실행의 frame, 대기 항목, 발행 큐 인자)을 host 값 표지로 걸러 방문하는 진입을 준다(`VmSession`의 방문 함수 — 실행 밖에서만).
  - `ScriptAssets`는 프레임 끝(스크립트 단계 밖)에 정해진 간격으로 표시 → 표시 없는 칸의 lease 해제를 한다(간격은 이름 있는 상수, 회수 지연은 그 간격까지). `CloseSession`·World 해제는 모든 칸을 놓는다.
  - 대안 1(instance별 고정 — 값을 얻은 instance가 Detach될 때 놓기)은 값이 VM 안에서 다른 instance로 옮겨 가면(Sparks 필드 쓰기는 host를 거치지 않는다) 옮겨 간 쪽이 죽은 값을 본다. 대안 2(session 끝까지 유지)는 미리 보기처럼 많이 읽고 버리는 쓰임에서 상주가 쌓인다. 대안 3(참조 계수)은 VM의 모든 Ref 복사 자리를 바꿔야 한다. 표시 회수는 UE의 UObject GC(주기 수집)와 같은 모양이다.
- **EI4-D5 로드 결과의 타입 검사:** `Soft<T>`의 `T`는 로드 때 검사한다(SL 7.4절 `LoadFailed`에 검증 실패가 든다 — 06장 f3 "로드 결과의 타입 검사는 EI4 `Soft.Load`가 한다"). VM `StartLoad`가 기대 타입을 받도록 VM·컴파일러 계약을 넓힌다(모양은 EI4a 상세). 엔진 `AssetRequest::expectedType`의 `TypeMismatch`를 `LoadFailed`로 돌려준다. 쓰는 자리에서 검사하는 안(native 인자 변환 때 IsA)은 잘못된 에셋을 받은 실행이 엉뚱한 자리에서 fault로 끝나 원인을 찾기 어렵다.
- **EI4-D6 완료 전달:** 요청은 `AssetManager::RequestAsset` + `OnReady(Game lane)`다. callback(Pump 안 — VM 실행 밖)이 결과를 에셋 표 칸에 담고 `CompleteLoad`를 부른다. 요청 handle의 관심 반환(`ReleaseHeld`)은 ticket을 놓는다(같은 에셋의 다른 요청은 그대로다 — AssetManager가 합친다).
- **EI4-D7 에셋 멤버 읽기는 EI4d로:** 에셋 값의 필드·함수는 에셋 Registry 접근(`With`)이 필요하고 쓰임이 데이터 에셋(SE-A5)이다. EI4a의 에셋 값은 넘기기(native 인자·`World.Spawn`)·비교·보관만 한다.

### 29.4 시험 방침

- 쿠킹 장면은 AssetTestFixtures(`ScriptSoftAssets.h` 등)를 넓혀 쓴다. 로드 순서·완료 시점은 시험이 Pump·IO gate로 정한다(시간·경쟁에 기대지 않는다).
- 하위 단계마다 양성·음성과 누수 0(VM ledger·에셋 표 칸·lease·ticket)을 본다. 할당 실패 전수는 host 경로마다 둔다.

### 29.5 EI4a 상세(개정 192)

- **나눔(a-D1):**

  | 조각 | 내용 |
  |---|---|
  | EI4a1 | 에셋 값·요청 handle(host 값 종류 둘), 표시 회수(VM 방문 진입), `Soft.Load`의 host 구현(기대 타입 검사·완료·관심 반환·오류 대응), 모듈 `ScriptAssets` |
  | EI4a2 | 에셋 타입 Sparks 필드·컨테이너 원소·struct 멤버(`T?`·`Array<T>` 등 — 엔진 칸 `SoftObjectReference`), 엔진 함수 인자·반환의 에셋 값 |
  | EI4a3 | `Assets.LoadAll`·`LoadRequest.Progress`(VM 결과 자리 Buf), instance당 진행 중 로드 상한(SL 2.6절 32 — admission 지연), `Assets.Find`·`Soft<T>`의 런타임 `Asset(...)`(경로 조회) |

- **a1-D2 `Soft.Load`는 host 언어 함수다:** 기대 타입(EI4-D5)을 host에 넘기는 길로, 컴파일러가 `X.Load()` 호출에 수신자 `Soft<T>`의 `T`를 타입 인자로 싣는다(참조 이름 `Soft.Load<T>` — `Assets.LoadAll<T>`와 같은 모양). host는 `ScriptLanguageBind`의 `typeArgument`로 `T`의 TypeId를 받는다.
  - VM: `Soft.Load`를 VM 함수 표에서 빼고 `VmLibrary::Deferred`에 넣는다. `VmHost::StartLoad`와 `VmLibrary::StartLoad`를 지운다. `WatchLoad`·`CompleteLoad`·`LoadRequest.IsDone`·`AWAIT`의 요청 대기는 그대로다.
  - 가짜 host(SparksTestHost): 언어 함수 `Soft.Load` 호출이 지금의 `StartLoad`와 같은 요청 객체와 기록(`  host load <lo>:<hi> -> #n`)을 만든다(`.run` golden은 바뀌지 않는다).
  - 대안(`StartLoad`에 타입 인자를 더하기)은 VM이 타입 참조를 따로 묶어야 하고, 같은 일을 하는 host 언어 함수 경로가 이미 있다.
- **a1-D3 host 값 종류 `Asset`·`LoadRequest`:** 번호는 `세대 << 24 | 칸`(칸 < 2^24, 세대는 24비트이고 0을 건너뛴다)이다. 칸 수·세대 폭은 이름 있는 상수다. 같은 AssetId는 에셋 표 칸 하나다(a-D3 — 같은 에셋의 값은 같은 bit).
- **a1-D4 host 값 종류 연산을 넓힌다:** `ScriptHostValueIds`를 `ScriptHostValueOps`로 바꾸고 연산을 더한다(하위 호환 없음).
  - `toId`·`fromId`(지금 그대로 — 엔진 Guid 칸).
  - `release(context, index)`: 유지 자원 host 값의 해제다(`VmHost::ReleaseHeld` 계약 — 사용자 코드 없음·할당 없음·실패 없음, 이미 놓은 번호도 받는다).
  - `watchLoad(context, index, take, value, error)`: 로드 요청 조회다(`VmHost::WatchLoad` 계약).
  - `claimsType(context, TypeId)`: 그 대상 타입의 값을 이 종류가 맡는지다(a1-D8 — `Asset` 종류는 `rocks::Asset` 파생).
  - `ScriptHost::ReleaseHeld`·`WatchLoad`는 handle의 host 값 종류로 연산을 고른다. host 값이 아니거나 연산이 없으면 지금처럼 무동작·`NotRequest`다.
- **a1-D5 VM 방문 진입:** `VmSession::VisitRefValues(visitor)`는 session이 쥔 모든 Ref 값을 방문한다(실행 중이면 `WrongContext` — 실행 조각의 레지스터는 방문하지 않으므로 실행 밖에서만 완전하다).
  - 방문 대상: instance 필드, 정지 실행 frame의 Ref 레지스터, 대기 항목이 쥔 값(`AWAIT.OWN`), 발행 큐·native 수신함의 인자, 보관한 반환 값, reload staging·은퇴 instance의 값.
  - 버퍼 안: 컨테이너의 Ref bank key·값, struct의 Ref 구역, Result의 Ref 값, 자식 버퍼(재귀). Text 버퍼의 host 값은 Ref가 아니라 방문하지 않는다.
  - 같은 값이 여러 번 올 수 있고 0은 건너뛴다. 방문 함수는 VM을 부르지 않는다.
- **a1-D6 runtime 수명 통지:** `ScriptRuntimeListener{context, frameEnd, closed}`를 `ScriptRuntime::AddListener`로 더한다(모듈 전 — 다른 등록과 같다. 이름은 기존 `StartObserver`와 겹치지 않게 Listener).
  - `frameEnd`: `ScriptWorldSubsystem`의 프레임 끝 단계(`EngineStage::ScriptFrameEnd`)가 `ScriptRuntime::NotifyFrameEnd()`로 부른다(스크립트 단계 밖).
  - `closed`: `ScriptRuntime::CloseSession`이 VM session을 닫은 뒤 부른다(VM이 쥔 값이 없다).
- **a1-D7 `ScriptAssets` 모듈:** `ScriptAssetBridge(AssetManager*)`와 session 확장(ScriptInput과 같은 모양 — `Extension()`·`Install`). install은 host 값 종류 둘, 언어 함수 `Soft.Load`, 관찰자를 등록한다.
  - bind: 서술자가 `zs2>x`이고 타입 인자가 `rocks::Asset` 파생 등록 타입이어야 한다(아니면 거부 — 영어 사유). AssetManager가 없으면 `WrongContext`다.
  - call: 요청 표 칸을 만들고 `RequestAsset(expectedType = T)` + `OnReady(Game)`을 건 뒤 요청 handle을 돌려준다. `RequestAsset`이 실패하면 이미 끝난 요청이다(`NotFound`는 `NotFound`, 나머지는 `LoadFailed` — SL 7.4절). 요청 표 칸 할당 실패는 `call.Fail(OutOfMemory)`다.
  - 완료(callback — Pump 안, VM 실행 밖): 성공이면 에셋 표 칸(같은 AssetId면 그 칸, 새 lease는 놓는다)의 값을 결과로 둔다. 실패면 오류 코드(`NotFound`·그 밖 `LoadFailed`)를 두고 에셋 id·엔진 오류를 Warning으로 남긴다(조용한 대체 금지). 그 뒤 `VmSession::CompleteLoad`를 부른다(기다리는 대기가 없으면 VM이 할 일이 없다 — 다음 `WatchLoad`가 결과를 본다).
  - `release`(요청): ticket을 놓고(진행 중이면 관심 반환 — 같은 에셋의 다른 요청은 그대로) 칸을 비운다. 결과 에셋 칸은 표시 회수가 놓는다.
  - 표시 회수 `Collect()`: 표시(VM 방문 + 살아 있는 요청의 결과) → 표시 없는 에셋 칸의 lease를 놓고 세대를 올린다. `frameEnd`가 `ScriptAssetCollectInterval`(60 프레임)마다 부르고, `closed`는 모든 칸과 요청을 놓는다. 공개 `Collect()`는 시험·메모리 압박용이다. 조회 `AssetCount()`·`RequestCount()`.
  - 수명: AssetManager와 bridge는 session보다 오래 산다. 게임 스레드 전용이다.
- **a1-D9 VM 대기 handle 표지(개정 193):** 지금까지 `VmWaitTag`가 비트 63이라 host 값(비트 63 — c2-D1)과 겹쳤다(VM이 로드 요청 host 값을 대기 handle로 보고 `AWAIT`가 ContractViolation). 대기 handle을 위 두 비트 01(비트 62만, `IsVmWaitHandle`)로 바꾸고 세대는 30비트로 줄인다. 객체 handle(칸 < 2^29)은 두 비트를 쓰지 않는다. `VisitRefValues`도 이 판정으로 대기 handle만 건너뛴다(host 값은 방문한다).
- **a1-D8 에셋 타입 Sparks 필드는 EI4a2까지 거부한다:** Sparks 클래스 필드·컨테이너 원소·struct 멤버의 대상 타입을 어떤 host 값 종류가 맡으면(`claimsType`) 등록은 Unsupported이고 문구에 EI4a2를 싣는다. 지금 그런 필드는 약한 객체 참조로 등록되어, 에셋 값을 담으면 엔진 쪽 읽기가 틀린다.
- **EI4a1 시험:**
  - 컴파일러: `X.Load()`의 IR·bytecode 덤프에 타입 인자(`Soft.Load<T>`), `Soft<T>?` 수신자.
  - VM: `VisitRefValues` — 필드·정지 frame·대기·발행 큐·버퍼 안(Array·Map key·값·struct·Result·중첩)의 값을 모두 방문, 실행 중 `WrongContext`.
  - `ScriptAssets`(쿠킹 장면 — AssetTestFixtures): 로드 성공(`try await X.Load()` → 값 `==`·같은 에셋 두 번 로드의 같은 값), 없는 에셋 `NotFound`, 타입이 다른 에셋 `LoadFailed`와 Warning, 결과를 꺼내기 전 요청 해제(블록 끝·취소)의 ticket 반환, 표시 회수(지역이 끝나면 다음 `Collect`에서 칸·lease 해제, 필드·배열·정지 frame에 남으면 유지), `closed`의 전부 해제, bind 거부(서술자·타입 인자·AssetManager 없음), 에셋 타입 필드 등록 거부, 할당 실패 전수.

### 29.6 EI4a1 구현(개정 193)

- **VM:** `VmSession::VisitRefValues`(`VmSessionVisit.cpp`) — instance 필드·버퍼, 살아 있는 정지 실행의 레지스터·버퍼, 로드 대기의 결과, 발행 큐·native 수신함의 인자, 보관한 반환 값(보수적)을 방문한다. reload의 임시 저장소(`$init` 동안만 있다)는 실행 중이라 방문 대상이 아니고, 은퇴 revision의 instance는 instance 표에 그대로 있어 같이 방문한다. a1-D9 대기 handle 표지. `Soft.Load`는 `VmLibrary::Deferred`이고 `VmHost::StartLoad`는 없다.
- **컴파일러:** `X.Load()`(수신자 `Soft<T>`·`Soft<T>?`)에 `T`를 타입 인자로 싣는다(`IrCalls.cpp` — 참조 이름 `Soft.Load<T>`). host bind는 타입 인자가 붙은 이름을 받는다(앞부분으로 맞춘다).
- **가짜 host:** 언어 함수 `Soft.Load`가 지금의 요청 객체·기록을 만든다. `.run` 지시 `refs`(VisitRefValues가 본 값 — 중복 없이 정렬)와 적합성 사례 `Run/Visit`.
- **ScriptRuntime:** `ScriptHostValueOps`(release·watchLoad·claimsType), `HostValueKindOfType`, `ScriptRuntimeListener`·`AddListener`·`NotifyFrameEnd`(ScriptWorld 프레임 끝 단계가 부른다), `CloseSession`·소멸의 `closed`, a1-D8 필드 거부(문구 `EI4a2`).
- **ScriptAssets 모듈:** `ScriptAssetBridge` — 에셋 표(같은 AssetId 칸 하나, 세대 24비트)·요청 표, `Soft.Load` bind(서술자 `zs2>x`, 타입 인자는 host registry의 `rocks::Asset` 파생 클래스 — bind 값은 기대 타입 표 번호), 요청(`RequestAsset` 실패는 끝난 요청 — Warning), 완료 callback(Pump 안 → `CompleteLoad`), 요청 해제의 티켓 놓기, `Collect`(방문 + 살아 있는 요청 결과로 표시), 프레임 끝 60번마다 회수, `closed`의 전부 해제. callback은 공유 link로 bridge에 닿는다(bridge가 먼저 소멸해도 늦은 취소 통지가 안전하다).
- **시험에서 정한 것:**
  - 에셋 값은 Sparks `==`로 비교할 수 없다(컴파일러 규칙 — 에셋 타입은 같음 비교가 없다). 같은 에셋의 같은 값은 에셋 표 칸 수로 본다. 에셋 값 같음 비교가 필요하면 SL 개정으로 따로 정한다(EI4a2 필드와 함께 본다).
  - 로드 대기는 `on Start()`(준비 대기)와 이벤트 handler·async 함수에서 된다(`on Tick()`은 기다릴 수 없다). 시험은 Start에서 로드한다.
  - 할당 실패 전수는 하지 않는다: bridge는 모듈 소유 할당자를 쓴다(공개 API에 할당자 인자 없음 — ScriptInput과 같다). 실패 경로(요청 칸·callback·에셋 표 칸)는 `OutOfMemory`·`LoadFailed`로 돌려준다.
- **시험:** SparksVm `WaitHandleSpace`, 적합성 `Run/Visit`(refs), ScriptAssets 9개(유지 중 회수가 남김·놓은 뒤 회수, 같은 에셋 같은 칸, NotFound·LoadFailed와 Warning, 진행 중 요청 해제의 티켓 반환, 프레임 끝 회수, 닫힘의 전부 해제, AssetManager 없음·에셋이 아닌 타입 인자 bind 거부, 에셋 타입 필드 거부).

### 29.7 EI4a2 상세(개정 194)

- **a2-D1 나눔:** EI4a2a는 에셋 타입 Sparks 필드·원소·멤버(엔진 칸), EI4a2b는 엔진 함수 인자·반환의 에셋 값(native 호출 경계 — 엔진 객체 참조 인자·반환의 대상이 에셋 타입이면 에셋 값)이다. 둘은 고치는 자리(필드 저장소·host 칸 변환 대 호출 서술자·인자 변환)가 달라 따로 시험한다.
- **a2-D2 저장:** Sparks 타입이 `T`·`T?`이고 `T`를 host 값 종류가 맡는(claimsType — `Soft<…>`는 아님) 클래스 필드·struct 멤버·배열 원소·Map 값은 VM Ref 1 slot의 host 값(0 = 없음)이고, 엔진 칸은 대상 `T`의 `SoftObjectReference`(경로 없음)다.
  - 같은 칸 종류인 `Soft<T>`(Scalar)와는 기록의 host 값 종류(필드 `hostValue`·원소 `elementHostValue`·멤버 `hostValue`)로 가른다. 분류(원소·키 분류)가 형식과 함께 host 값 종류를 돌려준다(`HostValueOfSlot`의 형식 추측을 걷는다 — InputAction의 Guid 칸도 같은 길).
  - a1-D8 거부를 걷는다.
- **a2-D3 VM → 엔진(toId):** 에셋 값의 에셋 표 칸 AssetId다. 놓인 칸(세대가 다름)은 계약 위반이라 그 읽기가 실패한다(host 원인 로그).
- **a2-D4 엔진 → VM(fromId):** host 값 종류 연산 `fromId`가 대상 타입을 받는다(`fromId(context, id, target, index)` — `ScriptHost::HostValueOfId`도 대상 타입을 받는다, InputAction은 쓰지 않는다). Asset 종류:
  - 에셋 표에 있는 AssetId면 그 칸이고, 없으면 `AssetManager::AcquireResidentLease`로 상주 에셋만 받는다(로드를 시작하지 않는다 — 엔진 쓰기는 동기다. 하드 참조 로드는 EI4c).
  - 거부(Warning에 에셋 id·자리 이름): 매니페스트에 없음, 상주가 아님(먼저 로드하라는 사유), 대표 에셋의 타입이 대상 `T`의 파생이 아님, AssetManager 없음, 에셋 표 칸 할당 실패. 경로가 있는 소프트 참조는 그 전에 거부한다(에셋 단위 — EI2f3).
  - 받은 값은 에셋 표 칸이 lease를 쥐고, 필드에서 사라지면 다음 표시 회수가 놓는다(a1-D7 그대로 — 쓰기 준비 뒤 취소도 같다).
- **a2-D5 없음과 필수 자리:** 빈 id는 `T?` 자리에서 없음(0)이고, `T` 자리(Optional 아닌 필드·멤버·배열 원소·Map 값)에서는 거부한다(InvalidArgument — VM의 null 아님 불변식). host 값 종류 모두에 같다(InputAction 포함 — 지금까지는 `InputAction` 자리에도 0을 넣었다). 기록에 필수 표지(`hostValueRequired`·`elementHostValueRequired`·멤버 `hostValueRequired`)를 둔다.
- **a2-D6 키:** 에셋 값은 같음 비교가 없어(29.6절) Set 원소·Map 키로 받지 않는다(등록 거부 Unsupported — 컴파일러도 거부).
- **a2-D7 bridge가 없을 때:** Asset 종류가 등록되지 않은 runtime(ScriptAssets 없음)에서 에셋 타입 필드는 약한 객체 참조로 남는다. ScriptRuntime은 AssetRuntime에 기대지 않아 에셋 타입을 스스로 알 수 없다. 그런 runtime에는 `Soft.Load`가 링크되지 않아 에셋 값이 생기지 않고, 엔진이 그 칸에 쓴 객체는 VM에서 에셋 값이 아니다(에셋 값을 받는 host 연산은 host 값 종류 확인에서 크게 실패한다 — a2b). 에셋을 쓰는 게임은 ScriptAssets를 설치한다.
- **EI4a2a 시험(ScriptAssets — 쿠킹 장면):**
  - 등록: 필드 `T?`·`Array<T>`·`Map<K, T>`·struct 멤버 `T?`의 엔진 칸이 대상 `T`의 소프트 참조, `Set<T>`·`Map<T, V>` 거부.
  - VM → 엔진: 로드해 필드·배열·Map·struct 멤버에 둔 값의 엔진 읽기가 AssetId다.
  - 엔진 → VM: 상주 에셋 쓰기(새 칸·이미 있는 칸 — 같은 값), 상주가 아닌 에셋·없는 에셋·타입이 다른 에셋·경로 있는 참조·`T` 자리의 빈 id 거부와 Warning, `T?` 자리의 빈 id는 없음.
  - 회수: 엔진이 쓴 값은 필드에 있는 동안 남고, 지운 뒤 `Collect`가 놓는다.
  - InputAction: 필수 자리의 빈 id 거부(a2-D5).

### 29.8 EI4a2a 구현(개정 195)

- **ScriptRuntime:** 원소·키 분류가 형식과 함께 host 값 자리(`HostValueSlot{kind, required}`)를 돌려준다(`HostValueOfSlot` 걷음). 에셋 대상(claimsType, `Soft<…>` 아님)의 클래스 필드·원소·Map 값·struct 멤버는 대상의 `SoftObjectReference` 칸이고 기록의 host 값 종류가 Asset이다. 변환 자리: 클래스 필드 Load·Prepare, 배열 원소 모양(Ref 1)·읽기·쓰기, Set·Map 칸 모양(`ErasedElementShape`)·`SlotFromVm`·`SlotToVm`, Sparks struct 멤버 모양·읽기·쓰기·참조 검사. 기록에 필수 표지(`hostValueRequired`·`elementHostValueRequired`·`keyHostValueRequired`·멤버 `hostValueRequired`).
- **host 값 연산:** `ScriptHostValueOps::fromId(context, id, target, index)`, `ScriptHost::HostValueOfId(kind, id, member, target, required)` — 필수 자리의 빈 id는 InvalidArgument("is empty, but the Sparks value is not optional"). 받지 못한 id의 문구는 "was not taken by host value kind"다.
- **ScriptAssets:** Asset 종류 `toId`(칸의 AssetId)·`fromId`(에셋 표 칸 또는 `AcquireResidentLease` — 대표 에셋 타입 대조는 `AssetManager::With` 안 `AcquireType(...).IsA(target)`, 거부 Warning 넷: AssetManager 없음·상주 아님·매니페스트에 없음·타입 다름, 칸 할당 실패).
- **시험에서 정한 것:** 에셋 값 Set 원소는 컴파일러가 먼저 거부한다("cannot be a set element" — a2-D6의 runtime 거부는 방어다). Sparks 엔진 티켓(`RequestAsset`)은 lease가 아니라 상주 단위의 lease 수에 들지 않는다(시험의 상주 확인은 `AcquireResidentLease`로 한다).
- **시험:** ScriptAssets 3개를 더하고 a1-D8 거부 시험을 걷었다(필드·원소·Map 값·struct 멤버의 등록 칸과 VM 값의 엔진 읽기·회수, 엔진 쓰기의 같은 칸·새 칸·없음, 상주 아님·없음·타입 다름·경로·필수 자리 빈 id 거부), 컴파일러의 에셋 Set 원소 거부, InputAction 필수 자리 빈 id 거부(ScriptHostValueKindTests).

### 29.9 EI4a2b 상세(개정 196)

- **지금 상태(코드 확인):** 스크립트에 노출된 엔진 함수 중 에셋을 받거나 돌려주는 것이 없다. World 쪽 엔진 API는 에셋을 `SoftObjectRef<T>`(Sparks `Soft<T>?`)로 받는다(컴포넌트의 메시·머티리얼·애니메이션 등). 에셋 객체 참조(`ObjectRef<T>` — T는 에셋 클래스)는 에셋 사이 참조(에셋 Registry 안)에만 있다.
- **문제:** SparksBinding B4는 객체 참조를 대상 클래스 `T?`로 표기하므로 에셋 클래스의 객체 참조 멤버도 `T?`가 된다. Sparks에서 그 타입의 값은 에셋 값(host 값)이라, 그런 멤버에 넘기면 엔진은 null(host 값 → 객체 handle 거부, 원인 Error)을 받고 엔진이 돌려준 에셋 객체 handle은 World Registry 밖이라 변환이 실패한다(`ToVm` WrongContext). 링크는 통과하고 실행 때 엉뚱한 자리에서 실패한다.
- **a2b-D1 링크 거부:** 엔진 함수 매개변수·반환, 엔진 필드(값·원소·키), 계산 속성, 엔진 struct 멤버, 엔진 이벤트 인자의 형식이 객체 참조(강·약)이고 대상을 host 값 종류가 맡으면(claimsType — 에셋 클래스) 그 참조의 묶기를 거부한다(Unsupported, 사유 "refers to an asset class by object reference; expose it as a soft reference (Soft<T>)"). ScriptAssets가 없는 runtime에서는 알 수 없다(a2-D7과 같다).
- **a2b-D2 변환은 소비자가 생길 때:** 에셋 값 ↔ 에셋 객체 handle(에셋 Registry — `lease.Object()`) 변환은 그 handle을 받는 엔진 쪽이 에셋 Registry 접근(`With`)을 함께 써야 해서, 받을 엔진 함수가 생길 때 그 함수 계약과 함께 정한다(12절 EI2f6c와 같은 방침). 에셋을 엔진에 넘기는 길은 지금 셋이다: `Soft<T>` 값(엔진 `SoftObjectRef<T>` 인자 — 로드한 에셋의 Soft는 Sparks가 이미 쥔다), 에셋 타입 Sparks 필드(엔진 칸은 소프트 참조 — a2-D2), 에셋 값을 받는 host 정의 엔진 함수(`World.Spawn(prefab, at)` — EI4b, 29.18절 b-D2).
- **MetaCompiler(binding 생성):** 에셋 클래스 대상 객체 참조를 노출하는 선언을 binding 생성 때 RMC 오류로 막는 것이 맞다(UHT처럼 선언 자리에서). binding 생성기 개정(SparksBinding B4 표의 객체 참조 줄)은 소비자가 생기거나 MetaCompiler 작업 때 같이 한다 — runtime 거부(a2b-D1)가 그때까지 원인을 링크 사유로 보인다.
- **EI4a2b 시험(ScriptAssets — 쿠킹 장면):** ScriptPack을 객체 참조로 받는 엔진 함수·필드(시험 fixture 타입)를 쓰는 Sparks 모듈의 링크 거부와 사유, 같은 멤버를 Soft로 받는 함수는 링크된다.

### 29.10 EI4a2b 구현(개정 197)

- **ScriptHost 링크:** `IsAssetObjectReference`(객체 참조 강·약이고 대상을 host 값 종류가 맡음)·`HoldsAssetObjectReference`(값·원소·키)로 엔진 함수 결과·매개변수, 엔진 필드, 계산 속성 getter 결과, 엔진 struct 멤버(값·원소), 엔진 이벤트 인자를 본다. 거부는 Unsupported와 사유 "refers to an asset class by object reference; expose it as a soft reference (Soft<T>)"다.
- **fixture:** `asset_fixture::ScriptSoftTarget`에 `WeakObjectRef<ScriptPack> held`(ScriptWritable)·`Takes(WeakObjectRef<ScriptPack>)`(ScriptCallable)를 더했다(안정 ID 등록).
- **시험:** ScriptAssets `AssetObjectReferenceMembersAreRejected` — `Takes` 호출·`Held` 읽기 모듈의 링크 거부와 사유, 같은 대상을 Soft로 받는 `Holds`는 링크된다. EI4a2 끝.

### 29.11 EI4a3 상세(개정 198)

- **지금 상태(코드 확인):** 컴파일러는 `Assets.LoadAll<T>(list)`(`LoadRequest<Array<T>>`)·`LoadRequest.Progress`(float 속성)·`Assets.Find<T>(path)`(`Soft<T>?`)를 타입 검사하고 host 언어 함수로 내린다(`VmLibrary::Deferred` — 지금은 링크 거부). VM의 로드 결과는 `Result<T>` 버퍼이고 값은 Ref 하나로 고정이다(`VmSessionAsync` — `Array<T>` 결과를 실을 수 없다). 경로 조회는 `AssetLoader::FindByPath(path)`(caseless, 없으면 NotFound)다.
- **a3-D1 나눔:**

  | 조각 | 내용 |
  |---|---|
  | EI4a3a | VM 로드 결과의 버퍼 값, `Assets.LoadAll<T>`, `LoadRequest.Progress` |
  | EI4a3b | instance당 진행 중 로드 상한(SL 9장 표 32 — admission 지연) |
  | EI4a3c | `Assets.Find<T>`, `Soft<T>` 자리의 런타임 `Asset(...)` 리터럴(경로 조회 — 하드 `T` 자리는 EI4c) |

- **a3a-D1 VM 로드 결과 값:** `VmHost::WatchLoad(request, take, VmLoadOutcome& out)`·`VmSession::CompleteLoad(request, const VmLoadOutcome&)`로 바꾼다(하위 호환 없음). `VmLoadOutcome{value, buffer, error}` — 성공 값은 Ref(`value` — 0이 아님) 또는 버퍼(`buffer` — 빌린 참조, VM이 Retain)다. 대기 항목은 받은 버퍼에 참조 하나를 쥐고(대기를 놓으면 Release), 재개는 `Result<T>`의 값 bank를 Buf로 둔다. `VisitRefValues`는 대기가 쥔 버퍼 안을 방문한다. `IsDone`은 그대로다.
- **a3a-D2 `Assets.LoadAll<T>`:** host 언어 함수(서술자는 컴파일러가 내는 `Array<Soft<T>>` 인자·요청 handle 결과 — bind가 확인한다, 타입 인자 T는 `Soft.Load`와 같은 검사). 요청 표 칸 하나가 원소마다 `RequestAsset(expectedType = T)` 티켓을 쥔다.
  - 모두 성공하면 원소 순서대로 에셋 값을 담은 VM 배열(Ref 1 원소)을 만들어 칸이 쥐고 `CompleteLoad`에 버퍼로 넘긴다(같은 에셋이 여럿이면 같은 값).
  - 처음 실패한 원소에서 끝난다: 그 오류(`NotFound`·그 밖 `LoadFailed`)와 Warning(에셋 id·원소 번호), 남은 티켓은 놓는다(SL 7.3절 "전부 성공하거나 하나의 오류").
  - 빈 목록은 바로 끝난 빈 배열이다. 원소 티켓 등록 실패는 그 원소의 실패다(a1-D7과 같다). 결과 배열 할당 실패는 `LoadFailed`와 Warning이다(조용한 대체 금지).
- **a3a-D3 `LoadRequest.Progress`:** 끝난 원소 수 / 전체 원소 수(0.0–1.0, 단일 `Load`는 원소 하나 — 끝나면 1.0, 빈 `LoadAll`은 1.0). 실패로 끝난 요청도 1.0이다(`IsDone`과 같다). UE `FStreamableHandle::GetProgress`(로드된 수 / 요청 수)와 같은 모양이다. 요청이 아닌 handle은 ContractViolation이다.
- **a3a-D4 회수:** 끝난 요청의 결과 배열 원소도 표시한다(a1-D7의 "살아 있는 요청의 결과"). 요청을 놓으면 배열 참조를 놓는다.
- **a3b-D1 admission:** 호출 instance(`VmHostCall::Viewer()` — 없으면 0, 한 묶음)의 진행 중 요청(엔진에 낸·안 끝난 요청)이 `ScriptAssetMaxLoadsPerInstance`(32)면 새 요청은 대기열에 둔다(요청 handle은 바로 준다 — SL 7.3절 "요청 생성은 실패하지 않는다", `IsDone` 거짓·`Progress` 0). 진행 중 요청이 끝나거나 놓이면 그 instance 대기열의 가장 오래된 요청부터 낸다: 완료 callback(Pump 안)과 프레임 끝 통지가 낸다(`release`는 할당할 수 없는 계약이라 거기서 내지 않는다 — 놓인 자리는 다음 프레임 끝까지 빈다). `LoadAll`은 요청 하나로 센다. 대기열에서 놓인 요청은 엔진에 내지 않는다.
- **a3c-D1 `Assets.Find<T>(path)`:** host 언어 함수: `FindByPath(path)` → 매니페스트 항목의 대표 에셋 타입이 T 파생이면 `Soft<T>?`의 값, 없거나 타입이 다르면 없음(null — 조회 API의 정상 결과, Verbose 로그). 경로 규칙 위반은 없음과 Warning이다. AssetManager가 없으면 링크 거부(`Soft.Load`와 같다).
- **a3c-D2 런타임 `Asset(...)`:** 리터럴 공급자 `Asset` — 기대 타입이 `Soft<T>`(·`Soft<T>?`)면 링크 때 경로를 조회해 AssetId를 묶는다(없는 경로·타입이 다름은 링크 거부와 사유). 기대 타입이 에셋 `T`(하드 참조)면 EI4c까지 링크 거부(사유에 EI4c). 컴파일 사전(EI4c)이 생기면 컴파일 때 같은 검사를 먼저 한다.
- **EI4a3 시험(ScriptAssets — 쿠킹 장면):**
  - a3a: `LoadAll` 성공(순서·같은 에셋 같은 값·결과 배열을 필드에 두면 회수가 남김), 원소 하나가 없음·타입 다름이면 그 오류와 Warning·남은 티켓 반환, 빈 목록, `Progress`(진행 중 0과 끝 1, 여러 원소의 중간 값), 끝나기 전 놓기의 티켓 반환. VM: 버퍼 결과 대기·방문(SparksVm 시험·가짜 host golden).
  - a3b: 33번째 요청이 대기열에서 기다렸다가 하나가 끝난 뒤 나감, 다른 instance는 막히지 않음, 대기열에서 놓은 요청은 엔진에 나가지 않음.
  - a3c: `Find` 성공·없음·타입 다름·경로 규칙 위반, `Asset("…")` Soft 리터럴 링크·없는 경로 링크 거부·하드 자리 링크 거부.

### 29.12 EI4a3a 구현(개정 199)

- **VM:** `VmLoadOutcome{value, buffer, error}`(`VmHost.h`), `WatchLoad(request, take, out)`·`CompleteLoad(request, outcome)`. 대기 항목 `loadBuffer`는 받은 버퍼에 참조 하나를 쥐고(`StoreLoadOutcome` — 실패면 버퍼를 받지 않는다) 대기를 놓을 때·session 소멸·World 상태 놓기(`ReleaseLoadBuffers`) 때 놓는다. 재개는 버퍼가 있으면 `Result`의 값 bank를 Buf로 두고 Result가 참조 하나를 더 쥔다. `VisitRefValues`는 대기 버퍼 안을 방문한다.
- **ScriptAssets:** 요청 칸은 원소 배열(`RequestElement` — 티켓·id·값·끝남)과 끝난 수를 쥔다. `Assets.LoadAll`(`A<zs2>>x`)·`LoadRequest.Progress`(`x>f64`) host 언어 함수, `StartRequest(ids, expected, all)`·`FinishElement`·`SucceedRequest`(LoadAll 결과는 `Execution().NewContainer`의 Ref 1 배열)·`FailRequest`(남은 티켓을 놓고 Warning "Sparks LoadAll failed at element {i} of {n} …"). 목록 원소 배치는 원소가 있을 때만 본다(빈 `[]` 리터럴은 배치가 비었다 — 시험에서 찾음).
- **가짜 host·golden:** `FakeHost`의 `Assets.LoadAll`·`LoadRequest.Progress`, golden `load #req [#a #b]` 지시(VM 배열 결과), `Run/LoadAll.spark`(성공·빈 목록·실패·놓기).
- **시험:** ScriptAssets `LoadAllKeepsListOrder`·`LoadAllSameAssetSharesValue`·`LoadAllFailsAtFirstError`·`LoadAllEmptyListSucceeds`·`LoadAllReportsProgress`(worker hold로 0.5)·`LoadAllAbandonDropsTickets`·`LoadAllNeedsAssetManager`. EI4a3a 끝.

### 29.13 EI4a3b 구현(개정 200)

- **ScriptAssets:** `ScriptAssetMaxLoadsPerInstance`(32). 요청 칸은 `viewer`(`VmHostCall::Viewer()`)·`expected`·`queued`·`flying`을 쥐고, bridge는 instance별 진행 수 `flights_`(0이 되면 항목을 지운다)와 FIFO 대기열 `queue_`(요청 번호)를 쥔다. `StartRequest`는 빈 목록이 아니고 진행 수가 상한이면 대기열에 둔다(대기열·진행 수 항목 할당 실패는 OutOfMemory — 호출 실패). `IssueRequest`가 원소 요청을 내고, 요청이 끝나면(`FinishElement`) `EndFlight`가 진행 수를 내린다.
- **admission 시점:** 완료 callback(`OnLoaded` — VM에 알린 뒤 그 instance의 대기 요청), 프레임 끝 통지(모든 instance — 매 프레임, 회수 주기와 별개). 놓기(`FreeRequest`)는 대기열 항목을 빼고 진행 수만 내린다. 대기열에서 낸 요청이 내자마자 끝나면(받지 않은 원소) VM 대기에 알린다(`NotifyDone`).
- **a3b-D2(구현 결정):** 원소 callback 할당 실패도 그 원소의 실패다(`LoadFailed`와 Warning — 대기열에서 낸 요청은 호출이 이미 끝나 호출 실패로 돌려줄 수 없다. 호출 때 낸 요청도 같은 규칙으로 맞췄다).
- **시험:** ScriptAssets `LoadAdmissionQueuesPastLimit`(33번째 요청은 대기열 — 티켓 32 + 다른 instance 1, 완료 뒤 모두 끝남), `LoadAdmissionFillsReleasedSlotsAtFrameEnd`(`var` 지역 요청을 null로 놓은 자리를 같은 Tick의 프레임 끝이 채움), `LoadAdmissionDropsReleasedQueuedLoads`. 시험 프로그램 `FloodProgram`은 상한만큼의 지역을 글로 만든다(요청은 지역에만 둘 수 있다). EI4a3b 끝.

### 29.14 EI4a3c 상세(개정 201)

- **지금 상태(코드 확인):** `Assets.Find<T>`는 host 언어 함수 참조로 링크되고 타입 인자 ID가 묶기 요청에 온다(`LoadAll`과 같다). `Asset(...)` 리터럴 참조는 결과 타입 이름 글자(`Soft<DataAsset>`·`DataAsset`)와 경로 글자만 싣고 타입 ID가 없다(`BytecodeRefCarriesStableId`에 Literal이 없다). 매니페스트 항목의 대표 에셋 타입(`CookedManifestEntry::type`)을 공개 API로 읽는 길이 없다.
- **a3c-D3 나눔:** a3c1 = `Assets.Find<T>`와 로더 읽기 `AssetLoader::AssetType`, a3c2 = 런타임 `Asset(...)` Soft 리터럴(리터럴 참조에 대상 타입 ID를 싣는 형식 변경이 따른다 — 컴파일러·verifier·링크 요청·ScriptHost 리터럴 요청, 상세는 a3c2 때).
- **a3c1-D1 `AssetLoader::AssetType(asset)`:** 매니페스트 항목의 대표 에셋(export 1) 타입을 준다(상주와 무관한 조회 — `FindByPath`·`FindPackage`와 같은 읽기, 콜백 중에도 된다). 오류: 초기화 전 InvalidArgument, 다른 스레드 WrongThread, 매니페스트에 없는 id NotFound. AssetSystem 11장 표의 `Loader()` 조회 목록에 더한다.
- **a3c1-D2 `Assets.Find<T>(path)`:** 서술자는 경로 `string`·결과 `Soft<T>?`다(bind가 확인한다, 타입 인자 T는 `Soft.Load`와 같은 검사 — 에셋 클래스가 아니면 거부, AssetManager가 없으면 링크 거부). 부르면 `Loader().FindByPath(path)` → `AssetType(id)`이 T 파생이면 그 id의 값, 없음(NotFound)·타입이 다름은 없음(null)과 Debug 로그(조회 API의 정상 결과 — UE `FindObject`처럼 없음이 흔하다), 경로 규칙 위반(InvalidArgument)은 없음과 Warning, 그 밖 오류(WrongThread 등)는 없음과 Error다. 로드는 시작하지 않는다(값은 `Soft<T>` — 로드는 `.Load()`).
- **a3c1 시험(ScriptAssets — 쿠킹 장면, 패키지에 경로 힌트):** 찾음(값으로 `Load`까지), 없는 경로, 타입이 다른 경로(EditableAsset), 경로 규칙 위반(Warning), 대소문자 다른 경로(caseless로 찾음), AssetManager 없음 링크 거부. 로더 `AssetType`: 있음·없음(AssetRuntime 시험).

### 29.15 EI4a3c1 구현(개정 202)

- **AssetRuntime:** `AssetLoader::AssetType(asset)`(매니페스트 `Find` → `type`). 시험 `AssetLoader_AssetTypeReadsManifest`(있음·NotFound), 콜백 중 읽기 시험(`TransactionCodeCannotReenter` 묶음의 읽기 목록)에 더했다.
- **ScriptAssets:** `Assets.Find`(`s>?<zs2>` — 결과 Scalar 3 [있음, AssetLo, AssetHi]), `BindFind`(이름·서술자 확인 뒤 `BindLoadType`), `CallFind`(없음 Debug, 경로 규칙 위반 Warning, 그 밖 오류 Error — 모두 null), `IsTypeOf(type, target)`.
- **시험:** ScriptAssets `FindLooksUpCookedPaths`(정확·caseless 찾음과 로드, 타입 다름·없는 경로 null, Warning 없음), `FindWarnsOnBadPaths`(앞 `/` 없는 경로), `FindNeedsAssetManager`. EI4a3c1 끝 — 남은 a3c2(런타임 Soft `Asset(...)`).

### 29.16 EI4a3c2 상세(개정 203)

- **지금 상태(코드 확인):** REFS 절은 모든 참조의 `id`·`owner`를 이미 쓰고 읽으며(형식 8), dump는 0이 아닌 id를 찍고, 링크는 `VmBindRequest::id`에 참조 id를 그대로 넘긴다. 막는 것은 verifier(엔진 선언 종류가 아니면 id·owner가 0)와 컴파일러(리터럴 참조에 id를 넣지 않음)뿐이다. 형식 버전은 그대로 둔다(같은 배치의 값 범위만 넓힌다 — 하위 호환은 고려하지 않는다).
- **a3c2-D1 리터럴 참조의 대상 타입 ID:** `Asset(...)` 리터럴 참조(결과 `Soft<T>`·하드 `T`)의 `id`는 대상 에셋 타입 T의 TypeId다(엔진 schema 타입 — 없으면 0). owner는 0이다. 다른 리터럴(`Tag`·`Action`·`Loc`·`Row`·`CVar`)은 id가 0이다. verifier: Literal은 owner 0(id는 있어도 된다).
- **a3c2-D2 리터럴 요청:** `ScriptLiteralRequest::target`(TypeId — 참조 id, 없으면 0)을 더한다. 공급자 없는 리터럴의 사유 단계(`LiteralStage`)는 id가 있는(에셋) 하드 참조 종류면 "hard asset references come with EI4c"다.
- **a3c2-D3 Soft 리터럴 공급자(ScriptAssets — kind `Soft`):** bind는 target이 에셋 클래스인지(`BindLoadType`과 같은 검사), AssetManager가 있는지 보고 `Loader().FindByPath(text)` → `AssetType` → T 파생인지 본다. 없는 경로·규칙 위반·타입 다름은 링크 거부와 사유(경로·이유)다. 값은 bridge의 리터럴 에셋 표 번호이고 배치는 Scalar 2(`AssetLo`·`AssetHi`)다. make는 창 0·1번에 id를 쓴다(결정적 — 초기값 캡처도 부른다). 표는 session을 닫을 때 비운다(모듈을 다시 링크하면 다시 묶는다).
- **a3c2 시험:** 컴파일러 golden(`Codegen/Encoding.bc`의 리터럴 참조 id), verifier(Literal owner 거부), ScriptAssets(필드 기본값과 지역의 `Asset("/Game/P1")` Soft 값으로 Load, caseless 경로, 없는 경로·타입 다름·규칙 위반 링크 거부 사유, 하드 `T` 자리 링크 거부 사유 EI4c, AssetManager 없음 링크 거부).

### 29.17 EI4a3c2 구현(개정 204)

- **컴파일러·VM:** `BcEncoder` IrNewLiteral이 `Soft<T>`·하드 `T` 결과의 T TypeId를 리터럴 참조 id에 싣는다. verifier(`BytecodeFile`)는 Literal의 owner만 0으로 본다. golden `Codegen/Encoding.bc`의 두 리터럴 참조가 id를 찍는다.
- **ScriptHost:** `ScriptLiteralRequest::target`, `LiteralStage(kind, target)`(`Soft` — ScriptAssets bridge, id 있는 하드 참조 — "hard asset references come with EI4c; use a Soft<T> here").
- **ScriptAssets:** 리터럴 공급자 `Soft`(`BindSoftLiteral` — 이름 지정 인자 거부, 대상 에셋 클래스·경로 조회·타입 검사, 값은 `literalAssets_` 번호·Scalar 2. `MakeSoftLiteral`), runtime이 닫히면 표를 비운다.
- **시험:** SparksStableIds `AssetLiteralRefsCarryTargetType`(Soft·하드 리터럴 id, owner 거부), ScriptAssets `SoftLiteralBindsCookedPaths`(필드 기본값의 엔진 읽기, 지역 caseless, 둘 다 로드), `AssetLiteralRefusals`(없는 경로·타입 다름·규칙 위반·하드 자리 EI4c·AssetManager 없음). 비-optional `Soft<T>` Sparks 필드는 아직 엔진 대응이 없어(EI5 — 클래스 등록 거부) 시험 필드는 `Soft<T>?`다. EI4a3 끝 — 다음 EI4b.

### 29.18 EI4b 상세(개정 205)

- **지금 상태(코드 확인):**
  - Prefab: `SpawnPrefab(PrefabWorld&, const AssetLease&, const SpawnPrefabParams&, AssetDiagnostic*)`(`Prefab/PrefabSpawn.h`)가 원형을 World에 편입하고(World::AdoptActors — 인스턴스 하나가 원자 hook 구간 하나) 그 구간 안에서 Awake·Enable을 돌린다. hook 구간이 실패하면 spawn이 실패하고(InvalidArgument — 원인은 hook 로그) 만든 객체는 장부 밖에서 파괴 요청된다. 게임 World의 PrefabWorld는 `PrefabSubsystem::Prefabs()`다.
  - `PrefabAsset`은 `ROCKS_CLASS()`라 스크립트에 보이지 않는다(Sparks에서 prefab 타입을 쓸 수 없다).
  - VM: 실행 중(`VmSession::Running()`)에는 `RunHook`·`RunLifecycleHook`·`NewInstance`(`AttachInstance`)·`RunInit`·`Detach`가 거부된다. 실행 문맥(`VmExecution`)은 stack 하나라 host 호출 안에서 다시 `Call`하면 바깥 frame이 무효가 된다(`running_`). ScriptRuntime `RunLifecycle`은 실행 중 진입을 `WrongContext`로 거부한다(11장 14절 — "VM 중첩 진입은 EI4에서 정한다").
  - 컴파일러: 생성 문맥 검사는 schema 함수의 `effects`에 `spawn`이 있는지로 한다(SL 03.13 — Awake는 생성 금지, Enable은 await만 금지, Tick은 `World.Spawn` 금지). conformance schema의 `World.Spawn`은 인자 없는 자리표시(`returns: Actor`, effects spawn)다. 엔진 schema 생성기(MetaCompiler)는 아직 없고 runtime 시험은 손으로 쓴 schema fixture를 쓴다.
- **b-D1 나눔:**

  | 하위 단계 | 내용 |
  |---|---|
  | EI4b1 | VM 중첩 진입(SparksVm): host 호출 안의 spawn 범위, 범위 안 instance 붙이기·`$init`·Awake·Enable·떼기, 같은 stack 위 경계 frame, 예산·호출 깊이 공유, 발행·로그·Changed 규칙. 시험은 SparksTestHost(conformance `World.Spawn()`을 FakeHost가 구현)와 Run golden |
  | EI4b2 | ScriptRuntime: host 정의 엔진 함수(`DefineHostFunction`), spawn 범위 안 수명 통로 중첩(Awake·Enable), 범위 안 instance 붙이기·떼기, Spawn 상한 계수(조각 1,024·단계 8,192) |
  | EI4b3 | 새 모듈 `ScriptPrefab`: `World.Spawn(prefab: PrefabAsset, at: Transform): Result<Actor>`, `PrefabAsset` 스크립트 노출 |
  | EI4b4 | g4c2: 값으로 고른 클래스의 생성(`World::SpawnActorDeferred`) — 이름·시그니처는 b4 상세에서 |
  | EI4b5 | g4b: `Class<T>.Create()`의 소유·수명 — b4와 같은 규칙으로 b5 상세에서 |

- **b-D2 `World.Spawn`은 host 정의 엔진 함수다:** schema의 `World`(문맥 타입) 함수로 선언하고(`effects: ["spawn"]`, `returns: "Result<Actor>"`(29.21절 b3-D3 — Sparks는 `Result<T?>`를 받지 않는다), 매개변수 `prefab: PrefabAsset`·`at: Transform`, 안정 ID), runtime은 (주인 TypeId, 함수 ID)가 같은 host 정의가 있으면 reflection 함수 대신 그 정의로 묶는다 — 15장 19.14절 f3e-D1의 host 정의 이벤트와 같은 모양이다.
  - 이유: SL은 생성 문맥을 schema `effects`로 정의하고(03.13) `World.Spawn`은 부록 B(언어 소유 API)에 없다. 그래서 언어 함수(prelude)로 두면 컴파일러가 이름으로 특례를 둬야 한다. `World` 문맥 객체(`ScriptWorldContext`, ScriptWorld)는 Prefab을 모르고, 다른 모듈 의존은 `Script<기능>` bridge에 둔다(EI4-D2). 그러니 reflection 함수로도 둘 수 없다. 컴파일러는 바꾸지 않는다.
  - 29.9절의 "host 언어 함수" 표현은 이 결정으로 고친다.
  - 엔진 schema 생성기가 생기면 host 정의 함수·이벤트도 schema에 실어야 한다(정의가 schema 조각을 낸다 — 그때 정한다).
  - 에셋 값 → lease 변환은 함수 구현 안에서 한다(ScriptAssets 공개 접근). 일반 엔진 매개변수의 에셋 객체 참조 거부(a2b-D1)는 그대로다.
- **b-D3 spawn 범위(EI4b1 — VM):**
  - `VmSession::BeginSpawn()`·`EndSpawn()`은 host 호출 안(실행 문맥이 돌고 있음)에서만 연다. 밖이면 `WrongContext`다.
  - 범위는 중첩된다(Enable이 다시 생성). 깊이 상한은 `VmMaxSpawnNesting = 16`이고, 넘으면 `CapacityExceeded`다. host는 그것을 부른 조각의 `BudgetExceeded` fault로 바꾼다(SL 8.4절 — native stack 보호와 같은 폭주 상한).
  - 범위가 열려 있으면 실행 중이어도 다음을 받는다:
    - `NewInstance`·`AttachInstance`
    - `RunInit`
    - `RunLifecycleHook`의 Awake·Enable(`spawning` 참)
    - `Detach` — 지금 열린 범위들에서 붙인 instance만이다. 그 밖은 지금처럼 `InvalidArgument`다.
  - 범위 밖의 실행 중 진입은 지금과 같이 거부한다. Start·Tick 계열·Disable·Destroy·물리 hook·`Call`·`RunHook`이 그렇다.
  - `EndSpawn`은 연 순서의 역순이어야 한다(아니면 `InvalidArgument`).
- **b-D4 중첩 실행(같은 stack):**
  - 중첩 진입은 같은 `VmExecution`의 stack에서 바깥 맨 위 frame의 끝(bank별 frame 크기) 위에 경계 frame을 두고 돈다.
    - 경계 frame이 반환하면 그 진입의 결과다.
    - fault·`ENDEXEC`·할당 실패는 경계 위 frame만 풀고(held 구간은 그 frame들만 멈춘다) 바깥 frame·레지스터는 그대로다.
    - 바깥 Run은 host 호출(`CALLN`·`CALLL`·`GETF`·`SETF`·`NEWLIT`·`CALLV` native)마다 돌아온 뒤 bank 포인터를 다시 잡는다(중첩 진입이 stack을 다시 할당했을 수 있다).
  - 중첩 진입 안의 `AWAIT`·`CALLW`는 `ContractViolation` fault다. 컴파일러가 Awake·Enable 문맥의 await를 막으므로 실행 중 안전망이다.
  - 예산은 부른 조각과 나눈다(SL 5.4절 "호출자의 실행 조각 안"):
    - 명령 예산은 부른 조각이 남긴 수다. 중첩 진입이 쓴 명령은 돌아온 뒤 부른 조각의 수에 더한다.
    - 메모리는 같은 ledger다.
    - 호출 깊이는 같은 frame stack이라 바깥과 중첩 frame을 합쳐 상한(256)을 본다.
    - 중첩 진입의 예산 초과는 그 진입의 fault(생성 실패)다. 부른 조각도 예산이 남지 않았으므로 다음 명령에서 `BudgetExceeded`다.
  - 진입 기록:
    - 중첩 진입은 진입 기록을 새로 열지 않는다(`BeginEntry`·조각 끝·전달 없음).
    - `Log.*`는 부른 진입의 기록 뒤에 순서대로 붙는다.
    - `emit`은 큐에 들어가 부른 조각이 반환하거나 정지한 뒤 전달된다(SL 5.4절).
    - Awake·Enable의 쓰기는 Changed를 내지 않는다(SL 5.3절). 억제를 중첩 동안 켜고 끝나면 바깥 값으로 되돌린다.
    - 지금 instance·Start·물리 상태는 중첩 동안 바꾸고 끝나면 되돌린다.
    - 실행 조각 관찰(16장 20.6절)은 부른 조각 하나로 센다. 중첩 진입은 조각 시작·끝을 내지 않는다.
  - fault:
    - 중첩 진입의 fault는 생성 경로 fault다. 기록은 `RecordFault`로 지금과 같다.
    - 그 진입이 큐에 넣은 발행만 버린다(진입 시작 때의 큐 길이부터 — 바깥 조각의 발행은 남는다).
    - 부른 조각은 fault가 아니다. host가 생성 실패로 바꾼다.
- **b-D5 EI4b1 시험(SparksTestHost):**
  - conformance schema `World.Spawn`의 반환을 `Actor?`로 한다. 규칙 golden은 `_ =`로만 쓰므로 그대로다.
  - FakeHost는 Run golden 명령 `spawns <Class>`로 정한 클래스를 `World.Spawn()`에서 만든다. 순서는 다음과 같다:
    1. `BeginSpawn`
    2. 새 객체·`NewInstance`·`RunInit`
    3. Awake
    4. Enable
    5. `EndSpawn`
  - 어느 단계든 fault면 `Detach`하고 null을 돌려준다.
  - golden `Run/Spawn`:
    - 중첩 hook 로그가 부른 함수 로그 사이에 순서대로 남는다.
    - 생성된 객체 필드를 부른 쪽이 곧바로 읽는다.
    - Awake fault → null이고 부른 쪽은 계속한다. 그 진입의 발행은 버리고 부른 쪽 발행은 남는다.
    - Awake 무한 반복 → 중첩 fault와 부른 조각 `BudgetExceeded`가 함께 난다.
    - Enable이 다시 생성한다(중첩 둘).
    - 깊이 상한을 넘으면 부른 조각이 `BudgetExceeded`다.
    - Enable의 `emit`은 부른 조각 뒤에 전달된다.
    - 중첩 진입 안 쓰기는 Changed를 내지 않고, 부른 쪽 쓰기는 낸다.
  - SparksVm 단위 시험: 범위 밖 `BeginSpawn` `WrongContext`, 범위 밖 실행 중 `NewInstance` 거부, 범위 안 다른 instance `Detach` 거부, `EndSpawn` 순서 위반.
- **b-D6 ScriptRuntime(EI4b2):**
  - `ScriptHost::DefineHostFunction(desc)`: owner(엔진 클래스 TypeId), id(schema 함수 ID), name(로그용), context, bind(서술자 확인 → 값 번호 또는 거부 사유), call(`VmHostCall` — 언어 함수 call과 같은 창)이다. 링크는 엔진 함수 참조의 (owner, id)가 같은 정의가 있으면 reflection 조회 전에 그 정의로 묶는다. 같은 (owner, id) 두 번은 `AlreadyExists`다. 모듈을 더하기 전에 등록한다(host 정의 이벤트와 같다).
  - `ScriptRuntime::BeginSpawnScope()`·`EndSpawnScope()`: host 정의 함수 구현이 생성 동안 연다(VM `BeginSpawn` 위). 범위 안에서는:
    - World 수명 통로(`RunLifecycle`)의 Awake·Enable이 중첩으로 돈다. 그 밖의 hook은 지금처럼 `WrongContext`다.
    - 스크립트 객체의 instance 붙이기·`$init`·떼기(생성 실패의 정리)가 된다.
  - Spawn 상한: `ScriptMaxSpawnsPerFragment = 1024`, `ScriptMaxSpawnsPerStage = 8192`(SL 8.4절). `BeginSpawnScope`가 범위를 열 때 셈하고, 넘으면 `CapacityExceeded`(원인 Error 로그)를 돌려준다. host 정의 함수는 이를 `BudgetExceeded` fault로 돌려준다(29.20절). 조각 수는 바깥 조각이 시작할 때, 단계 수는 스크립트 단계가 열릴 때 0이 된다.
  - 시험은 b2 상세에서 정한다.
- **b-D7 ScriptPrefab(EI4b3):**
  - 새 모듈 `ScriptPrefab`(ScriptRuntime·ScriptWorld·ScriptAssets·Prefab 의존)이 `World.Spawn`을 host 정의 함수로 등록한다.
  - `PrefabAsset`에 `ScriptType`을 더한다(Prefab 세션에 알린다).
  - 구현 순서:
    1. 에셋 값에서 lease를 얻는다(ScriptAssets 공개 접근 — 이 runtime의 에셋 값이 아니거나 풀렸으면 계약 위반 fault).
    2. 상한을 센다.
    3. spawn 범위를 연다.
    4. `SpawnPrefab(level = 지속 Level, transform = at)`.
    5. 범위를 닫는다.
  - 결과:
    - 성공은 실효 루트 0번 Actor다. Awake에서 자기를 파괴 요청했으면 스크립트가 null로 읽는다(SL 05 — UE `SpawnActor`와 같다, 반환 타입은 29.21절 b3-D3에서 `Result<Actor>`로 정정).
    - 실패는 `Error.SpawnFailed` Result이고 원인 Warning 로그 한 줄을 남긴다. Awake·Enable fault도 hook 구간 실패라 같은 길이다.
  - 생성된 Actor가 prefab lease를 쥐는지(SL 07 — "p가 사라져도 prefab이 해제되지 않는다")는 b3 상세에서 PrefabWorld 장부로 확인한다.
- **b-D8 g4c2·g4b:** 클래스 값 생성과 `Class.Create`는 소유자(World Actor 장부 대 부른 객체의 소유 칸)·반환 null 여부·허용 T를 한 규칙으로 정해야 한다(27.9절 g4b-D1). b3이 끝난 뒤 b4 상세에서 SL 3.8절부터 정한다.
- **b-D9 엔진 함수가 만드는 객체(개정 421):** 스크립트가 부른 보통 엔진 함수(C++)도 Sparks 클래스의 Actor·Component를 만들 수 있다.
  - 이유: spawn 범위는 생성 host 함수(`World.Spawn`·`World.SpawnActor`·`Actor.AddComponent`)만 열었다. 그래서 스크립트에 드러난 엔진 함수가 안에서 `World::SpawnActor`를 부르면 instance를 붙이지 못해 생성이 실패했다(예: 스크립트 능력의 `SpawnActor`, 조준이 띄우는 조준 표시). UE에서는 블루프린트가 부른 C++이 블루프린트 Actor를 만드는 데 제한이 없다.
  - World의 생성 함수들이 만드는 동안 범위를 연다([엔진 런타임](../EngineRuntime/17-ActorLifecycle.ko.md) 17.11절 ERD207). 엔진 함수를 쓰는 쪽은 아무것도 하지 않는다. World는 `ScriptObjectHost::BeginCreation`·`EndCreation`을 부르고, ScriptWorld가 `ScriptRuntime::BeginEngineSpawn`으로 넘긴다.
  - `BeginEngineSpawn()`은 스크립트가 돌고 있지 않거나 지금 조각이 이미 연 범위 안이면 아무것도 열지 않는다(`NoSpawnScope`). "지금 조각"은 범위를 열 때의 중첩 진입 깊이로 가린다(`VmSession::InFreshSpawn`). 생성 hook이 부른 엔진 함수가 다시 만들면 깊이가 다르므로 새 범위를 연다.
  - 엔진 함수의 생성은 생성 수 상한(조각 1,024·단계 8,192)에 세지 않는다. 그 상한은 스크립트의 생성 함수가 폭주하는 것을 막고, 엔진 함수가 몇 개를 만들지는 그 함수의 일이다. 겹침 상한(16)은 native stack을 지키는 것이라 똑같이 걸린다. 넘으면 World 함수가 `CapacityExceeded`로 실패한다. 부른 조각은 fault하지 않는다(엔진 함수가 실패를 처리한다).
  - 만들기와 깨우기를 나눈 생성(`SpawnActorDeferred` 뒤 `FinishSpawning`)은 두 범위에 걸친다. 깨우는 쪽이 instance를 자기 범위로 옮긴다(`VmSession::JoinSpawn`). 스크립트 밖에서 만들어 스크립트 안에서 깨우는 것도 같다.
  - 스크립트 객체(`World::CreateScriptObject`)는 지금처럼 스스로 범위를 열고 센다.
  - 시험(`ScriptWorldSpawnTests.cpp`): 범위를 열지 않는 엔진 함수가 만든 Actor·나눠 만든 Actor·Component의 Awake·Enable이 반환 전에 끝남, 밖에서 만든 Actor를 안에서 깨움, 1,025번 만들어도 상한에 걸리지 않음, Awake fault는 생성 실패, 겹침 상한.

### 29.19 EI4b1 구현(개정 206)

- **VmExecution:**
  - `CallNested`는 host 호출 안의 중첩 진입이다. 바깥 stack 묶음(레지스터·frame)을 깊이별 예비 묶음(`NestedStacks` — 용량을 다시 쓴다)과 바꿔 끼우고 돈다. Array move라 heap 버퍼 주소가 그대로여서 바깥 Run의 bank 포인터와 `VmHostCall` 창이 유효하다. 그래서 b-D4의 "host 호출 뒤 다시 잡기"는 필요 없다.
  - 명령 예산은 바깥 Run의 남은 수(`hostLimits_`·`runSteps_`)다. 쓴 수는 `nestedSteps_`에 모으고, 바깥 Run이 host 호출(CALLN 계열·CALLL host·CALLV·EMIT)에서 돌아와 더한다(`settle`).
  - 호출 깊이는 바깥 frame 수를 `depthBase_`에 더해 본다.
  - 중첩 중 `AWAIT`·`CALLW`는 `ContractViolation`이다.
  - `VmMaxSpawnNesting = 16`.
- **VmSession:**
  - `BeginSpawn()`(범위 번호 — 실행 밖 `WrongContext`, 깊이 초과 `CapacityExceeded`)·`EndSpawn(scope)`(가장 안쪽만). Instance는 `spawnScope`를 지니고 `InOpenSpawn`으로 판정한다.
  - 실행 중 허용:
    - `NewInstance`·`AttachInstance` — 범위가 열려 있을 때
    - `RunInit`·`Detach` — 열린 범위 instance
    - `RunHookImpl` — 열린 범위 instance의 Awake·Enable, 물리·onlyModule 아님
  - `Enter`가 실행 중이면 `CallNested`, 아니면 `Call`이다.
  - 중첩(inner)일 때 하지 않는 것: `BeginEntry`·`EndFragment`·`Drain`·`SettleWaits`.
  - 중첩일 때 하는 것:
    - 표지(keepLogs·억제·initializing·currentStart)를 되돌린다.
    - 생성 fault는 진입 시작 때의 큐 길이부터의 발행만 버린다.
    - Enable의 연결은 지금처럼 한다.
- **SparksTestHost:**
  - conformance schema `World.Spawn` 반환은 `Actor?`다(LSP 완성 시험 기대값도).
  - FakeHost `SetSpawnClass`·`Spawn`: 범위 → 새 객체 attach → `$init` → Awake → Enable 순이고, fault면 Detach·null이다. 깊이 상한은 `BudgetExceeded`이고 기록은 `spawn #n -> ...`이다.
  - `.run` 지시 `spawns <Class>`.
- **시험:**
  - golden `Run/Spawn`:
    - 로그 순서와 즉시 필드
    - 부른 조각 뒤 전달(`Started`·`Ready`)
    - Awake fault → null과 그 진입 발행 버림
    - 중첩 예산 초과 → 중첩 fault와 부른 조각 `BudgetExceeded`
    - Enable 연쇄 16 깊이와 상한
  - `SparksVmHost_SpawnScopeNeedsHostCall`.
- **확인:** SparksVm 68, Sparks 411, Script 275 — 모두 통과.

### 29.20 EI4b2 구현(개정 207)

- **ScriptHost:**
  - `ScriptHostFunctionDesc{owner, id, name, context, bind, call}`와 `DefineHostFunction(desc)`다(상한 `MaxHostFunctions = 64`). 오류는 다음과 같다(모두 원인 Error 로그):
    - 0인 owner·id나 null bind·call은 `InvalidArgument`다.
    - 같은 (owner, id)는 `AlreadyExists`다.
    - 상한을 넘으면 `CapacityExceeded`다.
  - 링크(엔진 함수 참조)는 (owner, id)가 같은 정의가 있으면 reflection 조회 전에 그 정의로 묶는다(`BindHostFunction`). 타입 인자는 거부하고, `bind(context, name, descriptor, TypeId{}, reason)`의 값 번호를 binding에 둔다.
  - 호출은 host 언어 함수와 같은 통로다(`CallNative`가 `language`가 있는 binding을 그 call로 보낸다).
- **ScriptRuntime:**
  - `DefineHostFunction(desc)`: 모듈을 더한 뒤면 `WrongContext`(원인 Error 로그)다. 그 밖은 host로 넘긴다.
  - `BeginSpawnScope()`·`EndSpawnScope(scope)`: VM `BeginSpawn`·`EndSpawn` 위다. 여는 것이 생성 하나를 센다.
    - 실행 밖이면 `WrongContext`다.
    - 조각 1,024·단계 8,192를 넘으면 `CapacityExceeded`이고 원인 Error 로그(`more than N spawns in one execution fragment|script stage`)를 남긴다.
    - 깊이 16을 넘으면 `CapacityExceeded`이고 원인 Error 로그(`spawns nest deeper than 16`)를 남긴다.
  - 조각 수는 바깥 조각이 끝날 때(`FragmentEnded`), 단계 수는 단계를 열 때(`BeginEventStage`) 0이 된다.
  - `RunLifecycle`: 실행 중에는 spawn 범위가 열려 있고 hook이 Awake·Enable일 때만 들어간다. 그 밖은 지금처럼 `WrongContext`다.
  - `ScriptLifecycleEntry`: 실행 중(중첩) 진입은 깊이만 올리고 내린다. host 경계 열기와 끝의 필드 통지·관찰자 비우기는 부른 조각을 연 바깥 진입이 한다.
  - instance 붙이기(ObjectRegistry 생성의 attach hook)·`$init`·떼기는 VM이 열린 범위 안에서 허용한다(29.19절). ScriptRuntime 쪽 변경은 없다.
- **시험(`ScriptWorldSpawnTests.cpp`):** 시험 bridge가 session 확장으로 `World.Spawn()`(schema 함수 ID `…0b01`, `Actor?`, effects spawn)을 정의한다. 부름마다 spawn 범위 안에서 `World::SpawnActor`를 부른다.
  - `ScriptWorldSpawn_AwakeAndEnableRunNested`:
    - 링크가 한 번 묶는다.
    - Maker의 Start가 반환 즉시 Crate의 Awake·Enable 값(11)을 읽는다.
    - 다음 프레임 Crate의 Start가 돈다(111).
    - 실행 밖 `BeginSpawnScope`는 `WrongContext`, 모르는 범위 닫기는 `InvalidArgument`, 모듈 뒤 정의는 `WrongContext`다.
  - `ScriptWorldSpawn_AwakeFaultReturnsNull`: Awake `Assert` fault → `SpawnActor` 실패 → null이고 부른 쪽은 계속한다(fault 하나, `AssertFailed`).
  - `ScriptWorldSpawn_FragmentLimit`: 1,025번째 생성 → `BudgetExceeded`, 생성은 1,024번이다.
  - `ScriptWorldSpawn_StageLimit`: Batch 9개 × 1,000 → 단계 8,192에서 `BudgetExceeded`다. 다음 프레임의 생성은 된다.
  - `ScriptWorldSpawn_NestingLimit`: Enable이 다시 만드는 사슬 → 생성 16번 뒤 17번째 범위 거부이고, 가장 안쪽 생성만 실패한다.
- **확인:** ScriptWorldSpawn 5, Script 280, Sparks 411 — 모두 통과.

### 29.21 EI4b3 상세(개정 208)

- **지금 상태(코드 확인):**
  - `SpawnPrefab(PrefabWorld&, const AssetLease&, const SpawnPrefabParams&, AssetDiagnostic*)`는 hook 안에서도 된다. 결과 `PrefabSpawnResult::actors`는 실효 루트 순서다. hook 구간이 실패하면 `InvalidArgument`이고 원인은 hook 로그다. 실패하면 아무것도 남기지 않는다.
  - 게임 World의 PrefabWorld는 `PrefabSubsystem::Prefabs()`(Cooked 구성, AssetManager에 붙기 전에는 null)다.
  - 장부가 원형 lease를 쥐어 상주가 spawn한 Actor 수명을 따른다(Prefab 12.5절 — 시험 `SpawnPrefab_LeaseReleasedWhenLastActorDies`). 그래서 SL 07의 "p가 사라져도 prefab이 해제되지 않는다"는 이미 성립한다. b3은 시험으로만 확인한다.
  - PF7g(aef683f19)가 `SpawnPrefabParams::migratedOverrides`를 더했다. b3은 overrides를 쓰지 않으므로(null) 영향이 없다.
  - `ScriptAssetBridge`는 에셋 값(host 값 `Asset`)의 칸에 lease를 쥐지만 밖으로 내주는 접근이 없다(`AssetOf`는 id만 준다).
  - VM `Result<T>`의 T가 Ref면 Buf Result 버퍼다(SparksVm LC5b3 — slot 0 코드, 그 뒤 값). host는 `VmExecution::NewResult(code, Ref bank, {값})`으로 만든다.
  - `Transform`은 Sparks 내장 수학 값이다(Scalar 10 slot — Location 3·Rotation 4·Scale 3).
- **b3-D1 모듈 `ScriptPrefab`(Engine/Source/Runtime):**
  - 의존: Core·ObjectRuntime·SparksVm·ScriptRuntime·ScriptWorld·ScriptAssets·AssetRuntime·World·Prefab.
  - `ScriptPrefabBridge`는 session 확장이다(ScriptAssetBridge와 같은 모양). 생성자는 `ScriptAssetBridge&`를 받는다.
  - install은 `World.Spawn`을 host 정의 함수로 등록한다. 값은 다음과 같다:
    - owner `ScriptWorldContext`
    - id 공개 상수 `ScriptPrefabSpawnFunctionId`(schema가 이 ID로 선언한다)
  - 에셋 bridge가 같은 session에 먼저 install되지 않았으면 `DependencyFailed`이고 사유를 남긴다. 그러면 BindWorld가 실패한다.
  - 엔진 schema 생성기가 없으므로 시험 schema가 함수를 손으로 선언한다: `{ "name": "Spawn", "id": <상수>, "parameters": [prefab: PrefabAsset, at: Transform], "returns": "Result<Actor>", "effects": ["spawn"] }`.
- **b3-D2 에셋 값 → lease:** `ScriptAssetBridge::LeaseOf(uint64 value) const`를 더한다. 에셋 값이 아니거나 놓인 칸이면 null이다. 스크립트가 쥔 값은 표시 회수가 놓지 않으므로, 부름 안에서 null이면 host 계약 위반이다. 그때는 `ContractViolation` fault이고 원인 Error 로그를 남긴다.
- **b3-D3 `World.Spawn(prefab, at)` 순서:**
  1. bind: 타입 인자를 거부한다. 서술자가 기대 모양(`x,x,t>R<x>` — 수신자·PrefabAsset·Transform → `Result<Actor>`)과 다르면 링크를 거부하고 사유를 남긴다.
  2. 창에서 prefab 값과 `at`을 읽는다. 결과를 쓰기 전에 읽는다(창이 겹친다).
  3. lease를 얻는다(b3-D2).
  4. PrefabWorld를 얻는다. session이 묶인 World의 `PrefabSubsystem::Prefabs()`다. 없으면 `Error.SpawnFailed`이고 Warning `World.Spawn needs the Prefab subsystem bound to an AssetManager`를 남긴다.
  5. `BeginSpawnScope`(29.20절)를 연다. `CapacityExceeded`는 `BudgetExceeded` fault, 그 밖의 실패는 `ContractViolation` fault다.
  6. `SpawnPrefab(prefabs, lease, {level = PersistentLevel(), transform = at})`를 부른다.
  7. 범위를 닫는다.
  8. 결과를 쓴다:
     - 실패는 `Error.SpawnFailed` Result다. Warning 한 줄에 에셋 id·오류·진단 코드를 남긴다. Awake·Enable fault도 hook 구간 실패라 같은 길이다.
     - 성공은 실효 루트 0번 Actor다. 다른 루트는 돌려주지 않는다.
     - 반환 타입은 `Result<Actor>`다. Sparks는 `Result<T?>`를 S0401로 거부하고(SL 08), schema 표기도 제네릭 안의 `?`를 받지 않는다. 그래서 성공 값 null은 표현하지 않는다.
     - Awake에서 자기를 파괴 요청한 Actor도 그 handle을 돌려준다. 파괴 대기 객체는 스크립트가 null로 읽으므로(SL 4.3절) SL 05의 "`World.Spawn`은 null을 돌려준다"와 같게 보인다(`if (let a = result.Value)`가 거짓이다).
- **b3-D4 `PrefabAsset` 노출:** `ROCKS_CLASS(ScriptType)`로 바꾼다. 필드는 노출하지 않는다(값 없음 — `asset_fixture::ScriptPack`과 같다). Prefab 세션에 알린다.
- **b3-D5 시험(`ScriptPrefab/Tests`):**
  - 장면: AssetRuntime `ManagerRig`(PrefabEditor `PrefabSpawnLeaseTests`의 LeaseScene처럼 PrefabAsset 쿠킹 패키지를 직접 쓴다)와, ScriptWorld·Prefab Subsystem을 둔 게임 World(`BindManager`)다. session에는 에셋 bridge와 prefab bridge를 차례로 붙인다.
  - 스크립트는 `Soft<PrefabAsset>` 필드(C++이 에셋 id를 쓴다)를 `try await`로 로드하고 `try World.Spawn(p, at)`을 부른다.
  - 확인:
    1. 성공 — Actor가 생기고 위치가 `at`이다.
    2. hook 실패 — `PrefabHookActor` Awake 실패 → `Error.SpawnFailed`이고 부른 쪽이 `catch`로 계속한다.
    3. 상주 — 스크립트가 p를 놓고 Collect한 뒤에도 Actor가 살아 있는 동안 prefab이 상주한다.
    4. bridge 순서 — 에셋 bridge 없이 install하면 실패하고 사유를 남긴다.
    5. 서술자 — 다른 모양으로 선언한 schema는 링크가 거부한다.

### 29.22 EI4b3 구현(개정 209)

- **ScriptAssets:** `ScriptAssetBridge::LeaseOf(value)`를 더했다. 에셋 값 칸의 lease 포인터이고, 에셋 값이 아니거나 놓인 칸이면 null이다. 포인터는 다음 Collect·runtime 닫힘 전까지 유효하다.
- **Prefab:** `PrefabAsset`은 `ROCKS_CLASS(ScriptType)`이다(필드는 노출하지 않는다).
- **ScriptPrefab(새 모듈):**
  - `ScriptPrefabBridge(ScriptAssetBridge&)`·`Extension()`·`Install`.
  - `ScriptPrefabSpawnFunctionId{0x53505046, 0x5350415701}`.
  - 진단 계수 `SpawnCalls()`·`SpawnFailures()`.
  - install 거부:
    - 다른 session이면 `InvalidArgument`다.
    - 에셋 bridge가 같은 session에 먼저 붙지 않았으면 `DependencyFailed`다.
    - 모두 영어 사유를 남긴다.
  - bind:
    - 타입 인자는 `InvalidArgument`다.
    - 서술자가 `x,x,t>R<x>`가 아니면 `TypeMismatch`다. 사유는 선언 서술자와 구현 서술자다.
  - call(29.21절 b3-D3 순서):
    - 창은 Ref 0 수신자·1 prefab, Scalar 0–9 Transform이다. 결과는 Buf Result(Ref 값 1)다.
    - 부르는 길:
      1. lease가 없으면 `ContractViolation`이고 Error 로그를 남긴다.
      2. PrefabWorld가 없으면 `Error.SpawnFailed`이고 Warning을 남긴다.
      3. `BeginSpawnScope`가 실패하면 `BudgetExceeded` 또는 `ContractViolation` fault다.
      4. `SpawnPrefab`(지속 Level, at)을 부르고 `EndSpawnScope`로 닫는다.
    - 결과:
      - spawn 실패는 Warning(에셋 id·오류·진단 이름)과 `Error.SpawnFailed`다.
      - 성공은 실효 루트 0번 Actor다.
  - 반환 타입 정정(b3-D3): `Result<Actor?>`는 Sparks가 S0401로 거부하고 schema 표기도 받지 않는다. 그래서 `Result<Actor>`로 했다. Awake 자기 파괴는 파괴 대기 Actor handle을 돌려주고, 스크립트는 그것을 null로 읽는다.
- **빌드:** `FoundationTests.Build.cs` — 시험 모듈·의존 목록에 ScriptPrefab, 시험 의존(ScriptRuntime·ScriptWorld·ScriptAssets·SparksCompiler·SparksTestHost·ObjectSerialization·AssetTestFixtures·ContentHashing·WorldBody·WorldTestFixtures), 내부 접근 AssetRuntime.
- **시험(`ScriptPrefabSpawnTests.cpp`):** 쿠킹 prefab은 둘이다(SubobjectActor, `failAwake` PrefabHookActor — 원형 World에서 인코딩, Cooked 구성 표). 게임 World는 ScriptWorld·Prefab Subsystem(`BindManager`)이다. Maker가 Start에서 `Soft<PrefabAsset>`을 await 로드하고 `World.Spawn(prefab, Transform(Location: vec3(100, 200, 0)))`을 부른다.
  - `ScriptPrefab_SpawnPlacesActor`:
    - Spawned 1이고 root 상대 위치가 (100, 200)이다. fault는 없다.
    - Collect 뒤 에셋 표가 비어도 prefab 패키지는 상주한다(장부 lease).
  - `ScriptPrefab_HookFailureIsSpawnFailed`: Failed 1, Made null, Warning이 남고 fault는 없다.
  - `ScriptPrefab_NeedsAssetBridge`: 에셋 bridge 없이는 World 초기화가 실패하고 사유를 남긴다.
  - `ScriptPrefab_DeclarationShapeChecked`: `Spawn(): Actor?` 선언은 링크가 거부하고 사유에 구현 서술자를 남긴다.
- **확인:** ScriptPrefab 4, ScriptAssets 28, Prefab 674, SparksBinding 23 — 모두 통과.

### 29.23 EI4b4 상세(개정 210)

- **지금 상태(코드 확인):**
  - SL은 `Class<T>`에 `Create(): T`만 정한다(03.08). Actor·component 등 참조 타입의 생성은 엔진 API다(03.10). 값으로 고른 클래스의 Actor 생성 API는 SL에 없다.
  - 스크립트에는 클래스 값 리터럴이 없다. 클래스 값은 엔진 필드·인자·반환(g4c1 — `Class<Base>?`)이나 스크립트 필드(C++·에디터가 쓴다)에서 온다.
  - World는 `SpawnActor(TypeId, SpawnParams)`(`SpawnParams::At(transform, level)`)를 가진다. 등록된 Actor 파생이 아니거나 abstract면 실패한다.
  - host는 클래스 slot을 `ScriptHost::ClassOfSlots`로 TypeId로 바꾼다(g4a).
- **b4-D1 `World.SpawnActor(type: Class<Actor>, at: Transform): Result<Actor>`:**
  - UE `UWorld::SpawnActor(UClass*, const FTransform&)`와 Rocks `World::SpawnActor`의 이름을 따른다. `World.Spawn(prefab, at)`과 이름을 나눈 이유는 schema 함수 이름이 겹칠 수 없어서다(오버로드 없음).
  - 반환은 `World.Spawn`과 같은 `Result<Actor>`다(29.21절 b3-D3). 부른 쪽은 `as?`로 좁힌다.
  - `type`은 null 없는 `Class<Actor>`다. 스크립트 필드 `Class<Actor>?`는 `if (let k = Kind)`로 풀어 넘긴다.
- **b4-D2 정의 자리:** ScriptWorld가 내장 지원으로 정의한다. ScriptSession이 runtime을 만들 때 시간 지원과 같은 자리에서 `DefineHostFunction`을 부른다. 새 모듈 의존은 없다.
  - owner는 `ScriptWorldContext`이고, id는 공개 상수 `ScriptWorldSpawnActorFunctionId`(`ScriptWorld/ScriptSession.h`)다.
  - 엔진 schema 생성기가 생기면 이 정의를 schema에 싣는다(b-D2와 같다).
- **b4-D3 순서(b3-D3과 같은 모양):**
  1. bind: 타입 인자를 거부한다. 서술자가 `x,zs1,t>R<x>`가 아니면 링크를 거부하고 사유를 남긴다.
  2. 창에서 클래스 slot과 `at`을 먼저 읽는다. `ClassOfSlots`가 실패(번호 0·표 밖)하면 `ContractViolation` fault다.
  3. session이 묶인 World가 없으면 `ContractViolation`이다. 스크립트 실행은 묶인 World 안에서만 일어난다.
  4. spawn 범위를 연다(상한 → `BudgetExceeded`).
  5. `World::SpawnActor(type, SpawnParams::At(at))`를 부른다(지속 Level).
  6. 범위를 닫는다.
  7. 결과를 쓴다:
     - 실패는 `Error.SpawnFailed`다. Warning 한 줄에 클래스·오류를 남긴다. Awake·Enable fault, abstract·미등록 클래스도 같은 길이다.
     - 성공은 그 Actor다. Awake 자기 파괴도 handle을 돌려주고 스크립트는 null로 읽는다.
- **b4-D4 `Class<T>.Create()`(b5)와의 관계:** Actor 파생 T의 `Create`는 b5에서 거부하는 쪽으로 정한다. Actor는 World가 소유하므로 위치가 필요하고 `World.SpawnActor`로 만든다. `Create`의 소유·허용 T는 b5 상세에서 정한다.
- **b4-D5 시험(ScriptWorld `ScriptWorldSpawnActorTests.cpp`):** 손 schema에 `World.SpawnActor`와 `Error`를 선언한다. Maker의 `Kind: Class<Actor>?` 필드는 C++이 쓴다. 확인할 것:
  1. 스크립트 클래스 — Awake·Enable이 반환 전에 돈다(값 11).
  2. 엔진 클래스(`SubobjectActor`) — root 상대 위치가 `at`이다.
  3. Awake fault — `Error.SpawnFailed`이고 fault는 생성된 객체의 것 하나다.
  4. 서술자가 다른 선언 — 링크가 거부한다.

### 29.24 EI4b4 구현(개정 211)

- **ScriptWorld:**
  - 공개 상수 `ScriptWorldSpawnActorFunctionId{0x53575341, 0x5350415701}`(`ScriptSession.h`)를 더했다.
  - 내장 지원 `detail::InstallSpawnSupport`(`ScriptSessionSpawn.h/.cpp`)를 더했다. `BindWorld`가 시간 지원 바로 뒤, 모듈 등록 전에 정의한다. 실패하면 Error 로그를 남기고 BindWorld가 실패한다.
  - bind: 타입 인자는 `InvalidArgument`다. 서술자가 `x,zs1,t>R<x>`가 아니면 `TypeMismatch`이고, 사유에 선언 서술자와 구현 서술자를 남긴다.
  - call(29.23절 b4-D3):
    - 창은 Scalar 0 클래스 번호, 1–10 Transform이다. 결과는 Buf Result다.
    - 계약 위반 fault(`ContractViolation`):
      - `ClassOfSlots` 실패나 null 클래스
      - 묶인 World·runtime이 없음
      - 범위 닫기 실패
    - spawn 범위 상한은 `BudgetExceeded` fault다.
    - `World::SpawnActor(type, SpawnParams::At(at))`가 실패하거나 ToVm이 실패하면 Warning(클래스·오류)과 `Error.SpawnFailed`다.
    - 성공은 그 Actor다.
- **시험(`ScriptWorldSpawnActorTests.cpp` — Maker의 `Kind: Class<Actor>?`를 C++이 쓰고 Start가 `World.SpawnActor(chosen, Transform(Location: vec3(100, 200, 0)))`):**
  - `ScriptWorldSpawnActor_ScriptClassRunsNested`: Crate의 Awake·Enable이 반환 전에 돈다(Seen 11).
  - `ScriptWorldSpawnActor_EngineClassPlacedAt`: `SubobjectActor` root 상대 위치가 (100, 200)이다.
  - `ScriptWorldSpawnActor_AwakeFaultIsSpawnFailed`: Failed 1, Made null, fault 1, Warning이 남는다.
  - `ScriptWorldSpawnActor_DeclarationShapeChecked`: 다른 모양 선언은 World 초기화(링크)가 실패하고 사유를 남긴다.
- **확인:** ScriptWorldSpawnActor 4, Script 288 — 모두 통과.

### 29.25 EI4b5 상세(개정 212)

- **지금 상태(코드 확인):**
  - SL은 `Class<T>`에 `Create(): T`(full)를 둔다(03.08, 04 표). 컴파일러 prelude에 `Class.Create`가 있고, VM library는 그것을 미구현 목록에 둔다(부르면 로드가 거부한다). `.spark`·시험 사용처는 없다.
  - Sparks class의 기반은 수명 타입(Actor 계열·`ScriptableComponent`·`WorldService`·`WidgetController`)이나 `DataAsset`(자리표시, 실행 중 읽기 전용)이다. 모두 소유자가 만든다:
    - Actor는 World가 만든다(`World.Spawn`·`World.SpawnActor`).
    - component는 owner Actor에 붙는다.
    - service는 World 시작이, widget controller는 UI가 만든다.
    - DataAsset은 에셋 로드로 얻는다.
  - World는 `AddComponent(actor, TypeId)`를 가진다. 초기화된 Actor면 OnRegister·Awake·Enable을 바로 돌리고(Start는 다음 Tick), 실패하면 정리한다. 파괴 대기 Actor는 `Destroyed`, 죽은 handle은 `StaleHandle`이다.
  - SL 01은 "실행 중 component 추가"를 full 기능으로 둔다. 03.11은 그것을 API 단위 full 기능으로 보고 binding schema에서 판정한다. 그 API는 아직 없다(component 생성 문법은 `let` 필드 초기값 자리뿐이다 — 4.5절).
- **b5-D1 `Class<T>.Create()`를 뺀다:** 소유자 없이 만들 수 있는 T가 없다. UE도 같다 — `NewObject`는 Outer를 받고, Actor는 `SpawnActor`, component는 `AddComponentByClass`로 만든다.
  - SL 03.08·04 표에서 빼고, 컴파일러 prelude와 VM 미구현 목록에서도 뺀다. 부르면 없는 멤버(S0326)다.
  - 소유자 없는 Sparks 데이터 class가 생기면 그때 다시 정한다.
- **b5-D2 `actor.AddComponent(type: Class<Component>): Result<Component>`:**
  - UE `AActor::AddComponentByClass`와 Rocks `World::AddComponent`를 따른다. 수신자는 아무 Actor나 된다(자기 자신만이 아니다).
  - 반환은 `Result<Component>`이고 부른 쪽은 `as?`로 좁힌다(b3-D3과 같은 이유 — `Result<T?>`는 S0401이다).
  - `Class<T>` 매개변수라 core 패키지에서 부르면 S1113이다(03.11). 이것이 "실행 중 component 추가"의 full 판정이다.
  - effects는 `spawn`이다(생성 — 03.13).
  - 부착·root 규칙은 `World::AddComponent`를 그대로 따른다. scene component의 상대 위치·부착 인자는 이번에 두지 않는다.
- **b5-D3 정의 자리:** b4-D2와 같다. ScriptWorld 내장 지원(`InstallSpawnSupport`)이 함께 정의한다.
  - owner는 `Actor` TypeId이고, id는 공개 상수 `ScriptWorldAddComponentFunctionId`(`ScriptWorld/ScriptSession.h`)다.
- **b5-D4 순서(b4-D3과 같은 모양):**
  1. bind: 타입 인자를 거부한다. 서술자가 `x,zs1>R<x>`가 아니면 링크를 거부하고 사유를 남긴다.
  2. 창에서 수신자(Ref 0)와 클래스 slot(Scalar 0)을 먼저 읽는다. `ClassOfSlots`가 실패하면 `ContractViolation` fault다.
  3. session이 묶인 World가 없으면 `ContractViolation`이다.
  4. spawn 범위를 연다. 상한(29.20절)을 넘으면 `BudgetExceeded`다.
  5. `World::AddComponent(actor, type)`를 부른다.
  6. 범위를 닫는다.
  7. 결과를 쓴다:
     - 실패는 `Error.SpawnFailed`이고 Warning 한 줄에 클래스·오류를 남긴다. 다음 경우가 모두 이 길이다:
       - 죽은 Actor·파괴 대기 Actor(수신자 handle은 살아 있어도 엔진 상태가 다를 수 있다)
       - abstract·미등록 클래스, 규칙 위반(`CheckComponentRules`)
       - Awake·Enable fault
     - 성공은 그 component다.
- **b5-D5 시험(ScriptWorld `ScriptWorldAddComponentTests.cpp`):** 손 schema에 `Actor.AddComponent`, `Component`·`ScriptableComponent`·`Error`를 선언한다. Holder의 `Kind: Class<Component>?` 필드는 C++이 쓴다. 확인할 것:
  1. 스크립트 component — Awake·Enable이 반환 전에 돈다(값 11). owner는 Holder다.
  2. 엔진 component(`SceneComponent`) — owner가 Holder인 component가 생긴다.
  3. Awake fault — `Error.SpawnFailed`이고 fault는 생성된 component의 것 하나다.
  4. 서술자가 다른 선언 — 링크가 거부한다.
  5. 컴파일러 conformance — `k.Create()`는 S0326이다.

### 29.26 EI4b5 구현(개정 213)

- **`Class<T>.Create()` 제거(b5-D1):** 컴파일러 prelude의 `Class.Create`와 VM library 미구현 목록의 `Class.Create`를 뺐다. conformance `Types/ClassCreate`로 확인한다. `k.Create()`는 S0326이고 위치는 멤버 접근 식(5:9)이다.
- **ScriptWorld:**
  - 공개 상수 `ScriptWorldAddComponentFunctionId{0x53574143, 0x4144444301}`(`ScriptSession.h`)를 더했다.
  - `detail::InstallSpawnSupport`가 `World.SpawnActor` 다음에 `Actor.AddComponent`를 정의한다(owner `Actor`).
  - bind: 타입 인자는 `InvalidArgument`다. 서술자가 `x,zs1>R<x>`가 아니면 `TypeMismatch`이고 사유를 남긴다.
  - call(29.25절 b5-D4):
    - 창은 Ref 0 수신자, Scalar 0 클래스 번호다. 결과는 Buf Result다.
    - 계약 위반 fault(`ContractViolation`): `ClassOfSlots` 실패나 null 클래스, 묶인 World·runtime이 없음, 범위 닫기 실패.
    - spawn 범위 상한은 `BudgetExceeded` fault다.
    - `World::AddComponent(actor, type)` 실패(죽은 수신자는 null handle이라 `StaleHandle`)나 ToVm 실패는 Warning(함수·클래스·오류)과 `Error.SpawnFailed`다.
    - 성공은 그 component다.
  - 실패 Warning과 결과 쓰기는 `World.SpawnActor`와 같은 helper를 쓴다(함수 이름을 인자로 받는다).
- **시험(`ScriptWorldAddComponentTests.cpp` — Holder의 `Kind: Class<Component>?`를 C++이 쓰고 Start가 `AddComponent(chosen)`):**
  - `ScriptWorldAddComponent_ScriptClassRunsNested`: Counter의 Awake·Enable이 반환 전에 돈다(Seen 11). owner는 Holder다.
  - `ScriptWorldAddComponent_EngineClassOwnedByReceiver`: `SceneComponent`가 Holder 소유로 생긴다.
  - `ScriptWorldAddComponent_AwakeFaultIsSpawnFailed`: Failed 1, Made null, fault 1, Warning이 남는다.
  - `ScriptWorldAddComponent_DeclarationShapeChecked`: 다른 모양 선언은 World 초기화(링크)가 실패하고 사유를 남긴다.
- **확인:** ScriptWorldAddComponent 4, Script 292, Sparks 411(conformance 저장소 corpus 포함) — 모두 통과. EI4b가 끝났다.

### 29.27 EI4c 상세(개정 214)

- **지금 상태(코드 확인):**
  - Sparks 필드·원소·멤버의 에셋 타입 `T`·`T?`는 이미 있다(EI4a2a). VM 값은 에셋 표 칸(lease)이고 엔진 칸은 대상 `T`의 `SoftObjectReference`다. 엔진 쓰기(`fromId`)는 상주 에셋만 받는다.
  - `Soft<T>?` 필드는 있고, 비 Optional `Soft<T>` 필드는 등록이 거부한다("Row and non-optional Soft: EI5"). 원소·멤버의 `Soft<T>`는 있다.
  - Sparks 필드에는 `FieldFlags::LazyLoad`가 없다. 그래서 본문(레벨·prefab)의 `Soft<T>` 값도 Hard 의존으로 모인다(LevelPackage 2.4절 — 기본은 Hard). SL 7.2절의 Soft 뜻과 어긋난다.
  - 하드 자리의 `Asset(...)` 리터럴은 링크가 거부한다(사유 "hard asset references come with EI4c").
  - 클래스 기본값 레코드는 non-null 참조를 거부한다(`ClassDefaultsReason::NonNullReference` — Soft 수집 hook이 실패한다). Soft 기본값 `Asset(...)`이 있는 Sparks 클래스는 레코드를 만들지 못한다.
  - 저장(`EncodeObjectFields`)은 필드를 먼저 encode하고(그때 Soft 수집 hook이 돈다) 기준과 같으면 뺀다. 그래서 override하지 않은 값의 Soft 참조도 이미 패키지 의존에 모인다(RuntimeClassMetadata "패키지 Dependencies = 저장된 참조 ∪ override하지 않은 값의 레코드 참조"가 저장 쪽은 성립한다).
  - 에셋 패키지 로드는 디코딩한 Soft 사용과 Dependencies가 같은지 대조한다(`PackageLoad.cpp`). 파일에 없는 값(기준)은 디코딩하지 않으므로, 레코드에 Soft 참조가 있는 export 타입은 대조가 어긋난다.
  - 컴파일 사전(`*.sparkdict.json`)에는 `tags`·`actions`·`cvars` 절이 있고 `assets` 절은 없다(24장 28절 h-D5).
- **c-D1 나눔:**

  | 하위 단계 | 내용 |
  |---|---|
  | EI4c1 | Sparks `Soft<T>`의 지연 표지(c-D2) |
  | EI4c2 | 엔진 SE-A2: 레코드의 non-null Soft 기본값과 로드 대조(c-D3) |
  | EI4c3 | 비 Optional `Soft<T>` 필드와 `Asset(...)` 기본값(c-D4) |
  | EI4c4 | 하드 `Asset(...)` 리터럴과 하드 값의 상주 해석(c-D5·c-D6) |
  | EI4c5 | `assets` 컴파일 사전 절과 내보내기(c-D7) |

- **c-D2 `Soft<T>`는 지연이다:** Sparks 클래스 필드·Sparks struct 멤버의 타입이 소프트 참조를 담고 그것이 모두 `Soft<…>` 표기면 `FieldFlags::LazyLoad`를 단다(`Soft<T>`·`Soft<T>?`·`Array<Soft<T>>`·`Set<Soft<T>>`·`Map<K, Soft<T>>`·`Map<Soft<T>, V>`).
  - 에셋 `T`·`T?`는 Hard 그대로다(SL 7.2절 하드 참조 — 담는 패키지가 함께 읽는다).
  - 한 필드에 `Soft<…>`와 에셋 `T`가 함께 있으면(`Map<Soft<A>, B>`) 표지를 달지 않는다. Hard가 이긴다 — 지연으로 두면 하드 값이 읽히지 않고, Hard로 두면 Soft 값을 더 읽을 뿐이다.
  - Sparks struct 필드 자체에는 달지 않는다. 멤버마다 자기 표지를 둔다(`effectiveFlags`는 바깥과 안쪽의 합이다).
- **c-D3 레코드의 non-null Soft(엔진 SE-A2 — RuntimeClassMetadata "참조 기본값과 의존"):**
  - 레코드는 non-null Soft 참조를 받는다. 강한·weak 객체 참조는 계속 null만이다(World 객체 참조 거부).
  - 레코드를 만들 때 Soft 참조 목록(값 경로·AssetId·객체 경로·EditorOnly·Required 표지)을 함께 모아 레코드에 둔다. 조회 API: `ClassDefaults`의 레코드 Soft 참조 목록.
  - 비교는 대상 정체성이다. wire가 (AssetId, 객체 경로)라 byte 비교가 곧 정체성 비교다(패키지 상대 index가 아니다).
  - 저장의 의존 수집은 바꾸지 않는다(위 지금 상태 — encode 뒤 생략).
  - 로드 대조: 레코드에 Soft 참조가 있는 타입의 export는 파일에 있는 값 경로(present 경로 — 차이 형식 로드의 override 집합과 같은 수집)를 모은다. 레코드 Soft 참조 가운데 경로가 present 경로(또는 그 앞부분 — 배열 필드는 통째)에 덮이지 않은 것을 디코딩 결과에 더한 뒤 대조한다. 이것이 "로드 대조도 기준 적용 결과로"다.
  - 레코드 지문은 Soft 참조를 담은 byte 그대로다. 기본값 에셋이 바뀌면 지문이 바뀌고, 쿠킹 패키지는 다시 쿠킹한다(기존 규칙).
- **c-D4 비 Optional `Soft<T>` 필드:**
  - 엔진 칸은 대상 `T`의 `SoftObjectReference`에 `FieldFlags::Required`를 단 것이다. 빈 값을 엔진이 쓰면 거부한다(`T` 자리와 같은 a2-D5 규칙 — InvalidArgument).
  - 초기값은 `Asset(...)` Soft 리터럴이거나 `@edit` 지정이다(SL 3.2절 — 지정 누락은 쿡 오류, 29.30절 c3-D1). 리터럴 make는 AssetId만 만들어 캡처된다. 레코드에 non-null Soft로 들어간다(c-D3).
  - 지연 표지(c-D2)를 단다.
- **c-D5 하드 `Asset(...)` 리터럴:** 기대 타입이 에셋 `T`·`T?`인 `Asset(...)`은 ScriptAssets가 묶는다.
  - bind는 Soft 리터럴과 같다: 경로 조회(caseless — a3c-D2), 대상 타입 대조, 거부 사유. 값 번호는 (AssetId, 대상 타입) 표의 칸이고, VM 배치는 Ref 1 slot이다.
  - make는 에셋 표 칸을 돌려준다. 같은 AssetId면 같은 칸이다. 새 칸은 **미해석**(lease 없음)으로 만든다. make는 AssetManager를 부르지 않는다(결정적 생성 — 초기값 캡처가 부른다).
  - 함수 본문의 하드 리터럴도 같다. 클래스의 의존이 되는 일(SL 7.2절)은 그 클래스를 담는 패키지 쪽 일이고, 본문 리터럴의 의존은 쿠킹이 모은다(EI9a4–a6에서 끝냄 — [Sparks 출시](../SparksRelease.ko.md) 4.1절). 지금은 해석 실패가 크게 드러난다(c-D6).
- **c-D6 미해석 칸과 해석:**
  - 에셋 표 칸은 상주(lease 있음)나 미해석(AssetId·대상 타입만)이다. `toId`·같음·보관은 둘 다 된다.
  - 객체가 필요한 자리는 쓰기 전에 칸을 해석한다(`AcquireResidentLease` — 대표 타입 대조 포함). 해석에 성공하면 칸은 상주가 되고, 그 칸이 표시 회수로 놓일 때까지 lease를 쥔다. 객체가 필요한 자리:
    - 엔진 함수 인자 변환(a2b)
    - `ScriptAssetBridge::LeaseOf`(`World.Spawn(prefab)` 등 bridge 사용자)
  - 해석 실패(상주 아님)는 Error 로그(에셋 id·경로 정보·"a hard asset reference is loaded by the level or prefab that holds the class; load it with Soft<T> otherwise")와 그 자리의 실패다. 인자 변환은 계약 위반 fault, `LeaseOf`는 null이다(부른 쪽의 기존 실패 길 — `World.Spawn`은 `Error.SpawnFailed`).
  - 엔진 쓰기(`fromId`)는 지금처럼 상주만 받는다(a2-D4). 본문 값은 담는 패키지가 읽어 두었어야 하는 데이터라 상주가 아니면 데이터 오류다.
  - SL 7.2절에 "하드 참조를 담는 패키지 밖에서 만든 instance(`World.SpawnActor` 등)는 그 에셋이 상주가 아니면 쓰는 자리에서 실패한다"를 더한다.
- **c-D7 `assets` 사전 절:**
  - 형식: `"assets": [ { "path": "/Game/P1", "type": "PrefabAsset" } ]`. path는 정규 에셋 경로, type은 대표 에셋 타입의 schema 이름이다. 경로 중복은 S1121이다.
  - 대조: `Asset(...)` 리터럴의 경로가 절에 없으면 S0433이다("Unknown asset '/Game/X'." — 가까운 경로 제시는 caseless 같음과 편집 거리). 절의 타입이 기대 타입 `T`(`Soft<T>`의 T 포함)의 파생이 아니면 S0434다("Asset '/Game/X' is a Texture2D, not a PrefabAsset."). 파생 판정은 binding schema의 base 사슬이다.
  - 절이 없으면 대조하지 않는다(런타임 링크가 같은 검사를 한다 — a3c-D2).
  - 내보내기: h-D4 내보내기 모듈이 AssetLoader 매니페스트의 에셋(경로·대표 타입)을 `assets` 절로 쓴다(경로 byte 순). 노출 타입(ScriptType)이 아닌 대표 타입의 에셋은 뺀다.
- **c-D8 시험:**
  - c1: 등록된 Sparks 필드·struct 멤버의 `LazyLoad` 표지(종류마다 양성·음성 — 에셋 `T`, 섞인 Map).
  - c2(ObjectSerialization·AssetRuntime): non-null Soft 기본값 레코드와 목록, 강한·weak는 여전히 거부, 차이 저장의 생략과 의존, 로드 대조(생략된 기본값 Soft가 Dependencies와 맞음·파일 값이 덮은 경로는 더하지 않음).
  - c3(ScriptAssets): 비 Optional `Soft<T>` 필드 등록·`Asset(...)` 기본값의 레코드·엔진 읽기, 빈 값 쓰기 거부.
  - c4(ScriptAssets·ScriptPrefab): 하드 리터럴의 미해석 칸·같은 칸, 해석 성공(상주 뒤 `World.Spawn`), 해석 실패 Error와 `Error.SpawnFailed`, 링크 거부 사유(없는 경로·타입 다름), 기존 "EI4c" 사유 시험을 바꾼다.
  - c5(SparksCompiler·도구): 사전 형식(S1121), 대조(S0433·S0434·가까운 경로), 내보내기 golden.

### 29.28 EI4c1 구현(개정 215)

- **ScriptRuntime(`ScriptClasses.cpp`):** `LazySoftSlots(value, element, key, 세 host 자리)`가 칸의 소프트 참조를 본다. 소프트 참조가 있고 host 값 Asset(에셋 `T`)이 없을 때 참이다. 클래스 필드와 Sparks struct 멤버의 FieldFlags에 그때 `LazyLoad`를 더한다(c-D2).
- **시험:** `ScriptAssets_SoftFieldsAreLazy`(필드 `Soft<T>?`·`Array<Soft<T>>`·`Set<Soft<T>>`·`Map<string, Soft<T>>`는 LazyLoad, `Map<Soft<T>, T>`·`T?`·struct 필드는 아님, struct 멤버 `Soft<T>?`는 LazyLoad·`T?`는 아님).
- **확인:** ScriptAssets_SoftFieldsAreLazy, Script 293 — 모두 통과.

### 29.29 EI4c2 구현(개정 216)

- **ObjectRuntime(`Object/ClassDefaults.h`·`TypeLease.cpp`):** `ClassDefaultsSoftReference{asset, effectiveFlags, stepCount, fieldIds[MaxPropertyPathSteps]}` — 대상 AssetId, 그 위치의 유효 플래그(EditorOnly·Required), 값 경로 단계마다의 필드 ID(원소·key 단계는 그 컨테이너 필드 ID). `ClassDefaults::SoftReferences(configuration)`이 구성마다 목록을 내준다(encode 순). 게시 블록은 상태 → Soft 목록(정렬) → 레코드 byte 순이고 크기 계산은 넘침 검사를 거친다.
  - c-D3의 "객체 경로"는 목록에 두지 않았다. 대조에 쓰는 Soft 사용은 에셋 단위다(Dependencies 행이 에셋 단위). 값 경로는 필드 ID 사슬로 둔다 — present 경로와 같은 사슬이라 덮임 판정이 바로 된다.
- **ObjectSerialization(`ClassDefaults.cpp`):** 레코드 hook이 Soft 참조를 거부 대신 목록에 모은다. 강한·weak non-null은 그대로 `NonNullReference`다. 결정성 확인용 두 번째 encode는 버리는 목록에 모은다. 선언 subobject 레코드는 목록 없이 부르므로 Soft도 여전히 `NonNullReference`다(subobject 기본값의 Soft 대조는 소비자가 생길 때).
- **AssetRuntime(`PackageLoad`):**
  - `PrepareContents`가 Validate 전에 export마다 클래스 레코드를 분류해(패키지 종류로 구성 — 쿠킹은 Cooked, 원본은 Editor) Soft 목록을 둔다. 하나라도 있으면 `PackageLoadHooks::TrackPresent()`로 present 경로 수집을 켠다.
  - `CrossCheck`는 레코드 Soft 참조 가운데 그 export의 present 경로(같거나 앞부분)에 덮이지 않은 것을 Soft 사용으로 더한 뒤 Dependencies와 대조한다(EditorOnly·Required는 유효 플래그에서).
  - `PresentCount()`는 `collectPresent` 옵션일 때만 센다 — 대조용으로 모은 present는 차이 형식 로드의 override 집합으로 내주지 않는다.
- **시험 fixture:** `TestSoftDefaultPart`(AssetTestFixtures — 생성자가 `SoftObjectRef<Asset> target`을 `TestSoftDefaultTarget`으로 둔다).
- **시험:**
  - `AssetPackage_RecordSoftReferencesMatchDependencies` — 쿠킹·원본 × 기본값 그대로(생략된 기준 Soft가 Dependencies에 있고 로드 성공)·다른 대상(파일 값이 덮어 기준 대상은 더하지 않음 — 의존에 없고 로드 성공).
  - `ClassDefaults_ConstructorContractViolations` — Soft 필드·struct 멤버·배열 원소 레코드가 이제 성공하고 Soft 목록(대상·경로)을 확인, Soft 없는 타입은 빈 목록.
  - `ClassDefaultsGolden` — 세 행(Soft 기본값 타입)이 실패에서 레코드 지문으로 바뀌었다.
- **확인:** AssetPackage_ 87, ClassDefaults 29, Graph 824, Asset 636, Prefab 674, Level 224, Script 293 — 모두 통과.

### 29.30 EI4c3 상세(개정 217)

c-D4를 구현 기준으로 좁히고 한 곳을 바로잡는다.

- **c3-D1 바로잡음 — 초기값 없는 `@edit` 필드:** 컴파일러는 기본값 없는 클래스 필드를 막지 않는다. SL 3.2절대로 `@edit`로 지정하거나 초기값을 두며, 지정 누락은 쿡 오류다. 그래서 c-D4의 "컴파일러가 막는다"는 틀렸다.
  - 초기값 없는 `@edit var Icon: Soft<T>;`는 VM에서 모든 slot이 0이다. 엔진에서는 빈 `SoftObjectRef`로 읽힌다(편집기가 지정하기 전).
  - 칸의 `FieldFlags::Required`가 쿡 오류를 만든다. 레코드 인코딩은 Required 검사를 끄므로 레코드는 null을 담는다. 패키지 저장·쿠킹은 `rejectMissingRequired`라 지정하지 않은 값이 저장 실패가 된다(RequiredMissing — 필드 경로).
- **c3-D2 배치:**
  - VM `Soft<T>`는 Scalar 2(`[AssetLo, AssetHi]`), `Soft<T>?`는 Scalar 3(`[있음, AssetLo, AssetHi]`)이다.
  - 클래스 필드와 Sparks struct 멤버는 bytecode 칸 수로 가른다(`Class<T>`·`Class<T>?`의 1·2와 같은 방식 — 23장 27.9절 g4c1-D3).
  - host 변환은 한 쌍이 맡는다:
    - `ScriptHost::SoftSlotsOf(asset, count, member, slots)`(엔진 → VM).
    - `SoftOfSlots(slots, count, member, out)`(VM → 엔진).
    - count 3은 지금 규칙 그대로다(없음은 모든 slot 0, VM이 만들 수 없는 값은 원인 로그 뒤 거부).
    - count 2: 엔진 → VM의 빈 id는 원인 로그 뒤 InvalidArgument다. VM → 엔진의 `[0, 0]`은 빈 참조다(c3-D1 미지정).
- **c3-D3 클래스 필드:**
  - 타입 표기 `Soft<…>`(끝이 `?`가 아님)·Scalar 2인 필드를 등록한다. 대상 규칙은 `Soft<T>?` 필드와 같다(대상 TypeId 있음, interface 아님, 등록됨).
  - 엔진 칸은 대상의 `SoftObjectReference`이고 플래그는 `Required`·`LazyLoad`(c-D2)를 더한다.
  - 엔진 쓰기의 빈 값은 Error 로그("… is a required Soft field; an empty soft reference cannot be written") 뒤 InvalidArgument이고, 값은 그대로 둔다.
  - 등록 거부 사유 "Row and non-optional Soft: EI5"에서 Soft를 뺀다.
- **c3-D4 Sparks struct 멤버:**
  - `Soft<T>` 멤버(Scalar 2)를 받는다. 멤버 칸에는 `Required`를 단다.
  - 엔진 → VM 변환과 VM → 엔진 읽기는 c3-D2의 한 쌍이다. 빈 값을 담은 엔진 struct 값을 스크립트로 넘기면 InvalidArgument다.
- **c3-D5 기본값:**
  - `Asset(...)` 초기값은 Soft 리터럴 make(EI4a3)가 AssetId만 만든다. 생성자가 그 값을 칸에 둔다.
  - 레코드는 non-null Soft로 받는다(c-D3 — `ClassDefaults::SoftReferences`에 그 필드가 있다).
- **c3-D6 시험 `ScriptAssets_RequiredSoftFields`:**
  - 등록 표지: `Required`·`LazyLoad`.
  - `Asset(...)` 초기값 필드: 엔진 읽기와 레코드 Soft 목록.
  - 초기값 없는 `@edit` 필드: 빈 읽기.
  - 쓰기: 빈 값 거부(값 유지), 다른 에셋 쓰기와 VM 읽기.
  - struct 멤버 `Soft<T>`: 등록, 엔진 경로 읽기·쓰기, 빈 값 거부.

### 29.31 EI4c3 구현(개정 218)

- **SparksCompiler(`BcClasses.cpp`):** `FieldTargets`가 `Soft<T>`(Scalar 2) 필드·멤버에도 대상 TypeId를 싣는다(지금까지 3 slot만 — 2 slot 필드는 대상 없음으로 등록이 거부됐다).
- **ScriptRuntime:**
  - `ScriptHost.h`에 상수 `ScriptSoftSlots`(2)·`ScriptOptionalSoftSlots`(3)와 정적 `SoftSlotsOf`·`SoftOfSlots`를 더했다(c3-D2). 최상위 엔진 Soft 읽기(`FromScalars`)도 `SoftOfSlots`(count 3)를 쓴다.
  - `ScriptClasses.cpp`:
    - 필드 분류가 `Soft<…>` 표기·Scalar 2를 받는다(`IsRequiredSoftFieldType`). 필드 칸에 `Required`를 단다.
    - 필드 get·set은 `field.location.slots`로 한 쌍을 부른다. 빈 쓰기는 "… is a required Soft field; an empty soft reference cannot be written to it" 뒤 InvalidArgument다.
    - struct 멤버 칸에도 `Soft<T>`(Scalar 2)면 `Required`를 단다.
  - `ScriptHostStruct.cpp`:
    - 멤버 모양 검사가 Soft 멤버 2·3 slot을 받는다.
    - 엔진 → VM은 경로 거부 뒤 `SoftSlotsOf`(멤버 slot 수)로 바꾼다. `MemberFromScalars`는 `SoftOfSlots`로 읽는다.
- **시험:** `ScriptAssets_RequiredSoftFields`(c3-D6) — 레코드에 들어가도록 필드는 `@edit`다(`@edit`·`@save`가 없는 필드는 Transient라 레코드 밖이다).
- **함께 고침:** `SparksBinding_WidgetEventsCompile`의 멤버 이름 `Volume`이 병합으로 생긴 엔진 `Volume` 타입과 겹쳐(S0312) `Loudness`로 바꿨다(별도 커밋).
- **확인:** ScriptAssets_RequiredSoftFields, Script 294, Sparks 411(코퍼스 포함, 위 이름 수정 뒤 WidgetEventsCompile 재확인) — 모두 통과.

### 29.32 EI4c4 상세(개정 219)

c-D5·c-D6을 구현 기준으로 정한다.

- **c4-D1 공급자 연결:** 하드 리터럴의 링크 이름은 대상 타입 표기다(`ScriptPack`·`PrefabAsset?` — 종류마다 다르다). 그래서 ScriptHost가 대상 TypeId로 공급자를 찾는다.
  - 이름으로 찾은 공급자가 없고, 요청에 대상 TypeId가 있고, 종류가 `Soft`가 아니면 하드 에셋 공급자를 쓴다(종류 이름 `ScriptHardAssetLiteralKind` = "Asset").
  - ScriptAssets bridge가 install 때 Soft 공급자와 함께 등록한다. bridge가 없으면 링크 사유는 "hard asset references are registered by the ScriptAssets bridge"다.
- **c4-D2 bind:** Soft 리터럴과 같은 조회다(같은 함수로 묶는다 — 경로·대상 타입·거부 사유). 값 번호는 리터럴 에셋 표(Soft와 같은 표 — AssetId)의 칸이다. 배치는 Ref 1이다(`T`·`T?` 둘 다 — `T?`의 없음은 0).
- **c4-D3 make와 미해석 칸:**
  - 에셋 표의 같은 AssetId 칸을 돌려준다. 없으면 lease 없는 칸(미해석)을 만든다. AssetManager는 부르지 않는다.
  - 결과는 host 값 `Asset`이다. VM `==`는 비트 비교이므로, 같은 에셋은 리터럴이든 로드 결과든 엔진 쓰기든 같은 칸이어야 한다.
  - 할당 실패는 `call.Fail(OutOfMemory)`다(Loc 리터럴과 같다).
- **c4-D4 해석:** `ResolveAsset(칸)`이 미해석 칸에 `AcquireResidentLease`를 부르고, 대상 타입은 bind가 이미 보았다.
  - **성공:** 칸이 lease를 쥔다.
  - **실패:** Error 로그 뒤 실패다. 로그는 에셋 id, 오류, 다음 사유를 담는다: "a hard asset reference is loaded by the level or prefab that holds the class; load it with Soft<T> otherwise".
  - **해석을 부르는 자리:**
    - `LeaseOf(value)`: 이제 비 const다. 해석에 실패하면 null이다.
    - 엔진 쓰기 `AssetOfId`: 있는 칸이 미해석이면 해석한다(상주가 아니면 지금처럼 거부).
    - `AdoptAsset`(로드 결과): 있는 칸이 미해석이면 새 lease를 그 칸에 넣는다.
  - `AssetOf`·`toId`·같음은 해석하지 않는다.
- **c4-D5 `World.Spawn`:** prefab 값의 `LeaseOf`가 null일 때 두 경우를 가른다.
  - `AssetOf`가 id를 주면(해석 실패) `Error.SpawnFailed`다(원인은 해석 Error 로그 — `SpawnFailures`에 센다).
  - id도 없으면(놓인 칸) 지금처럼 계약 위반 fault다.
- **c4-D6 회수 두 단계:** 캡처된 클래스 초기값(runtime의 클래스 기록 — 9절 SR-D10)은 VM session 밖이라 `VisitRefValues`가 보지 않는다. 그 값이 가리키는 리터럴 칸이 회수되면, 뒤에 만든 instance가 놓인 칸을 받는다.
  - `VmSession::VisitInitialRefValues(values, visit, context)`(정적)가 캡처의 Ref·Buf를 방문한다. 초안 쓰기 값(`componentValues`)은 bank를 모르므로 Ref로 본다(보수적).
  - `ScriptRuntime::VisitCapturedRefValues(visit, context)`가 자기 클래스 기록의 캡처를 모두 방문한다.
  - `Collect`:
    - session 값이 표시한 칸은 그대로 둔다.
    - 캡처만 가리키는 칸은 칸을 두고 lease만 놓는다(미해석으로 돌아간다 — 상주를 instance 없이 붙잡지 않는다).
    - 둘 다 아니면 칸을 놓는다.
- **c4-D7 시험:**
  - ScriptAssets `ScriptAssets_HardLiteralSlots`:
    - 필드 초기값과 본문의 같은 리터럴이 같은 칸이다(본문 값을 필드에 써도 엔진 읽기가 같은 id, `AssetCount` 1, lease 없음 — `Leases` 0). 에셋 값에는 Sparks `==`가 없다.
    - 엔진 읽기는 그 id다.
    - 캡처 칸은 instance가 없어도 회수 뒤 남는다. instance가 쥐면 표시된다.
    - 해석 뒤 그 값을 쥔 instance가 없으면 회수가 lease를 놓는다.
  - ScriptAssets `ScriptAssets_AssetLiteralRefusals`: 하드 자리의 없는 경로·타입 다름 사유(기존 "EI4c" 사례를 바꾼다), bridge 없는 하드 리터럴 사유.
  - ScriptPrefab:
    - `ScriptPrefab_HardLiteralSpawns`: 미리 상주시킨 prefab의 하드 리터럴로 `World.Spawn`이 성공한다.
    - `ScriptPrefab_UnresolvedHardLiteralFails`: 상주가 아니면 해석 Error 로그와 `Error.SpawnFailed`(fault 없음).

### 29.33 EI4c4 구현(개정 220)

29.32절대로 구현했다.

- **VM:** `VmSession::VisitInitialRefValues`(정적)가 캡처 값의 Ref·Buf와 초안 쓰기 값(Ref로 봄)을 방문한다.
- **ScriptRuntime:**
  - `ScriptRuntime::VisitCapturedRefValues`가 캡처가 있는 클래스 기록을 모두 방문한다.
  - `ScriptHardAssetLiteralKind`("Asset")를 둔다.
  - `BindLiteral`은 이름으로 찾은 공급자가 없고 대상 TypeId가 있으며 종류가 `Soft`가 아니면 이 공급자를 쓴다.
  - 공급자가 없을 때 링크 사유는 "hard asset references are registered by the ScriptAssets bridge"다.
- **ScriptAssets bridge:**
  - Soft와 하드 bind가 `BindLiteralAsset` 하나를 쓴다.
  - `MakeHardLiteral`은 `SlotFor(AssetId)`로 칸을 찾거나 미해석 칸을 만든다.
  - `ResolveAsset`은 `LeaseOf`(이제 비 const)·`AssetOfId`·`AdoptAsset`에서 부른다.
  - `AssetOfId`는 lease가 있는 칸만 바로 돌려준다. 미해석 칸은 상주 확인을 거쳐 그 칸에 lease를 넣는다.
  - `AssetSlot.pinned`가 캡처만 가리키는 칸을 표시한다. `Collect`는 이 칸의 lease만 놓는다.
- **ScriptPrefab:** `CallSpawn`은 `LeaseOf`가 null이고 `AssetOf`가 id를 주면 "the hard prefab reference is not resident"로 실패한다(`Error.SpawnFailed`, `SpawnFailures`에 셈).
- **시험:**
  - `ScriptAssets_HardLiteralSlots`(c4-D7).
    - 엔진 lease 수는 `Pump` 뒤에 반영된다. 그래서 `Preload`의 확인 lease를 `Pump`로 놓은 뒤 기준을 잰다.
    - 회수 뒤에도 `Pump`한 다음 센다.
  - `ScriptAssets_AssetLiteralRefusals`: 하드 자리의 없는 경로·타입 다름 사유를 확인한다. bridge가 없을 때는 Soft·하드 리터럴 둘 다 확인한다.
  - `ScriptPrefab_HardLiteralSpawns`·`ScriptPrefab_UnresolvedHardLiteralFails`.
- **확인:** ScriptAssets 31, ScriptPrefab 6, Script 297, Sparks 411(코퍼스 포함) — 모두 통과.

### 29.34 EI4c5 상세(개정 221)

c-D7을 구현 기준으로 정한다.

- **c5-D1 나눔:**

  | 하위 단계 | 내용 |
  |---|---|
  | EI4c5a | Core 경로 키, 사전 `assets` 절 읽기, 컴파일 대조(S0433·S0434), SL 개정 |
  | EI4c5b | 내보내기 `assets` 절 |
  | EI4c5c | 언어 서버 `Asset` 리터럴 자동완성(h3-D1의 "Asset은 EI4") |

- **c5-D2 경로 키(Core):** 런타임 경로 조회(`AssetLoader::FindByPath`)는 대소문자 무시 키로 찾는다. 키는 구성 요소마다 `TryMakeNameComponentKey`이고, 지금은 AssetRuntime 안(`CheckPathHint`)에만 있다. 컴파일 대조가 같은 키를 써야 컴파일과 링크의 판정이 같다. 그래서 공용 함수로 올린다.
  - `TryMakeNamePathKey(path, scratch, key)` → `Result<usize>`(구성 요소 수, Core `Text/NameComponent.h`).
    - path는 '/'로 시작하고 '/'로 나눈 이름 구성 요소들이다(빈 구성 요소 없음). 구성 요소마다 `ValidateNameComponent` 뒤 '/'와 `TryMakeNameComponentKey`를 key에 붙인다.
    - 오류: 규칙 위반은 InvalidArgument, 할당 실패는 그 오류다. 실패하면 key 내용은 정해지지 않는다.
  - AssetRuntime `CheckPathHint`가 이 함수를 쓴다. byte 상한(`CookedManifestMaxPathBytes`)과 구성 요소 둘 이상(마운트 + 이름)은 AssetRuntime 규칙으로 남는다.
- **c5-D3 사전 형식(SparksCompiler `LiteralDictionary`):**
  - `LiteralKind::Asset`, 절 `"assets": [{ "path": "/Game/P1", "type": "PrefabAsset" }]`.
  - S1121 사유:
    - 절이 배열이 아님. 항목이 객체가 아님. key(`path`·`type` 둘 다 필수, 다른 key 없음).
    - `path`·`type`이 빈 문자열이거나 문자열이 아님.
    - 경로가 경로 규칙(c5-D2, 구성 요소 둘 이상 — `AssetPathMinComponents`)에 맞지 않음: "An asset path is '/'-separated name components, as in '/Game/Props/Door'."
    - 같은 키의 경로 중복: 뒤쪽 자리에 "The asset path 'X' appears twice."(대소문자만 다른 경로도 중복이다 — 매니페스트도 키가 유일하다).
  - 질의:
    - `NameAt(Asset, i)`: 경로, byte 순.
    - `AssetTypeAt(i)`: 대표 타입 이름. 범위 밖은 Fatal이다.
    - `FindAsset(path, index)` → `Result<bool>`: 키로 찾는다. 경로 규칙에 맞지 않으면 없음(false)이고, 할당 실패만 오류다.
    - `Nearest(Asset, …)`: 기존과 같은 규칙이다. 대소문자만 다른 경로는 이미 찾았으므로, 편집 거리를 ASCII 대소문자 무시로 잰다.
- **c5-D4 컴파일 대조(`CheckDictionary.cpp`):** `Asset(...)`의 기대 타입이 정해진 뒤(하드 `T`·`T?`, 소프트 `Soft<T>`·`Soft<T>?`) 경로 문자열을 대조한다. 절이 없으면 끝이다.
  - **없는 경로 — S0433:** 메시지 "Unknown asset '/Game/X'.". 고치기는 가까운 경로(한도 `LiteralSuggestionDistance`)가 있으면 "Write '/Game/Y'.", 없으면 "Cook the asset and export the dictionary again, or use 'Assets.Find<T>(path)' at run time."다.
  - **타입 다름 — S0434:**
    - 사전의 타입 이름을 엔진 타입 이름 공간에서 찾는다. 그 타입이 기대 `T`의 파생(`IsDerived` — binding schema base 사슬, 같은 타입 포함)이 아니면 S0434다.
    - 메시지 "Asset '/Game/X' is a Texture2D, not a PrefabAsset.", 고치기 "Use the path of a 'PrefabAsset' asset, or change the expected type."
    - 이름이 schema에 없는 타입이면(노출되지 않은 타입) 파생이 아니다.
  - 진단 위치는 경로 문자열이다(다른 검증 리터럴과 같다). 두 사전 파일의 `assets` 절 중복은 기존 절 중복 규칙(S1121)이다.
- **c5-D5 내보내기(`SparksDictionaryExport`):**
  - 원천 `SparksDictionarySources.assets`(`SparksDictionaryAssets{manifest, types}`)를 둔다.
    - `manifest`: `const CookedManifest*` — 에셋 경로 힌트와 대표 타입.
    - `types`: `Span<const SparksDictionaryAssetType>{id, name}` — 노출 에셋 타입 표(binding schema의 `kind: "asset"` 타입 id·이름). 부르는 쪽이 schema에서 모은다.
    - 엔진 TypeRegistry는 ScriptType 지정을 모른다(MetaCompiler만 안다). 그래서 노출 판정은 schema 표가 한다.
  - `manifest`가 null이면 절을 쓰지 않는다(다른 원천과 같다).
  - 대표 타입이 표에 없는 에셋, 경로 힌트가 빈 에셋은 뺀다. 경로 byte 순으로 `{path, type}`을 쓰고, 절 순서는 `cvars` 뒤다.
  - 모듈 의존에 AssetRuntime을 더한다(Developer 모듈이라 출시 대상에는 링크하지 않는다).
  - Sandbox `--export-sparks-dictionary`는 노출 타입 표가 없어 `assets` 절을 쓰지 않는다(Sandbox의 태그·액션 빈 절과 같은 사정이다). 프로젝트 사전은 Strata가 schema 폴더와 매니페스트로 쓴다(h2-D5 — 알림만).
- **c5-D6 언어 서버(c5c):**
  - h3-D1 자리 판정에 `Asset`을 더한다. `Compilation::LiteralCallKind`가 `Asset`을 `LiteralKind::Asset`으로 낸다.
  - 후보는 사전 `assets` 경로다. 기대 타입이 정해졌으면(`T`·`Soft<T>`의 T) 대표 타입이 `T`의 파생인 것만 낸다(c5-D4와 같은 판정 — 컴파일러 공개 질의 `Compilation::AssetFits(module, call, index)`).
  - 항목 `detail`은 타입 이름이다. 거르기·상한·`textEdit`·순서는 h3-D2와 같다. 경로의 '/'도 `filterText`가 통째로 거른다.
- **c5-D7 시험:**
  - Core: `TryMakeNamePathKey`(성공·키·구성 요소 수, '/' 없음·빈 구성 요소·규칙 위반, 비ASCII 키).
  - AssetRuntime: 기존 FindByPath 시험이 그대로 통과한다.
  - `SparksLiteralDictionary_Assets*`:
    - 읽기와 질의(byte 순·타입·키 찾기·대소문자).
    - S1121 사유마다 위치·메시지.
    - 대조: 있음·대소문자만 다름(통과)·없음과 가까운 경로·제시 없음·하드/소프트·`T?`·파생 통과·다른 타입·schema에 없는 타입·절 없는 사전.
    - 할당 실패 전수.
  - 적합성 corpus: `Engine.sparkdict.json`에 `assets` 절과 사례 `Types/DictionaryLiterals`의 Asset 줄.
  - 내보내기: golden(byte 순·노출 표 거르기·빈 경로 제외·원천 없음), 컴파일러 reader 왕복.
  - 언어 서버(c5c): 자동완성 golden(전체·접두·타입 거르기·기대 타입 없음·사전 절 없음).

### 29.35 EI4c5a 구현(개정 222)

29.34절 c5-D2–D4대로 구현했다.

- **Core:** `TryMakeNamePathKey(path, scratch, key)` → `Result<usize>`(`Text/NameComponent.h`). AssetRuntime `CheckPathHint`가 이 함수를 쓰고, byte 상한과 구성 요소 둘 이상은 그대로 본다.
- **SparksCompiler 사전:**
  - `LiteralKind::Asset`과 `assets` 절 읽기를 더했다. 항목은 경로·타입·키를 둔다.
  - 질의: `AssetTypeAt`, `FindAsset`(키 순 번호 `assetKeys_`의 이분 탐색). `Nearest`는 에셋이면 ASCII 대소문자 무시 거리로 잰다.
  - 중복 검사는 키 순으로 한다. 대소문자만 다른 경로도 중복이다.
  - S1121 메시지의 명사구에 관사를 함께 넘기게 바꿨다("an asset entry", "An asset path"). 기존 문구는 그대로다.
  - `Compilation::dictionaryFor_` 초기값을 종류 넷으로 늘렸다.
- **대조(`CheckDictionary.cpp` `CheckAssetLiteral`):**
  - 메시지는 관사 문제를 피해 c5-D4 문구를 바꿨다: "Asset '/Game/X' has type 'Texture2D', not 'PrefabAsset'."
  - 고치기도 바꿨다: "Use the path of an asset of type 'PrefabAsset', or change the expected type."
  - 경로 규칙에 맞지 않는 리터럴 경로는 없는 경로(S0433)다.
- **SL:** 3.5절 사전 대조, 3.10절 검증 리터럴, 8장 S0433·S0434·S1121 표.
- **적합성 corpus:**
  - `Schema/Engine.sparkdict.json`에 `assets` 절을 더했다. corpus가 쓰는 경로 다섯이다.
  - `Types/DictionaryLiterals`에 `AssetPaths`(대소문자만 다름 통과·S0433 제시·S0434)를 더했다. `Assets`는 예약 이름이다.
- **시험:**
  - `NameComponentPath_KeyAndComponents`.
  - `SparksLiteralDictionary_AssetsReadAndFind`·`_AssetsS1121`·`_AssetsAllocationFailure`·`_AssetsChecked`·`_AssetsUnchecked`(새 파일 `SparksLiteralDictionaryAssetTests.cpp`).
- **확인:** 모두 통과.
  - NameComponent 7, AssetLoader 58, CookedManifest 22, SparksLiteralDictionary 23.
  - Sparks 416: 첫 실행에서 corpus 세 시험이 `Assets` 예약 이름으로 실패했고, 이름을 바꾼 뒤 Conformance 24가 통과했다.

### 29.36 EI4c5b 구현(개정 223)

29.34절 c5-D5대로 구현했다.

- **SparksDictionaryExport:**
  - `SparksDictionaryAssetType{id, name}`, `SparksDictionaryAssets{manifest, types}`, `SparksDictionarySources.assets`.
  - `ExportAssets`가 매니페스트 항목마다 대표 타입을 노출 표에서 찾는다. 경로가 비었거나 표에 없으면 뺀다. 남은 것을 경로 byte 순으로 `cvars` 뒤에 쓴다.
  - 노출 표가 비면 빈 `assets` 배열이다(매니페스트가 있으면 절은 쓴다).
  - 모듈 공개 의존에 AssetRuntime을 더했다.
- **Sandbox:** 바꾸지 않았다(노출 표가 없어 `assets` 절을 쓰지 않는다).
- **Strata:** 셸 사전 내보내기(`ShellSparksDictionary`)가 프로젝트 매니페스트와 schema 폴더의 노출 에셋 타입으로 이 원천을 채우는 일은 Strata 세션에 알렸다(h2-D5).
- **시험:** `SparksDictionaryExport_AssetsGoldenAndRoundTrip`.
  - golden: 경로 byte 순, 대문자가 앞, 노출되지 않은 타입·빈 경로 제외, 같은 byte.
  - 컴파일러 reader 왕복: 대소문자 무시 찾기, 타입, 뺀 에셋은 없음.
  - 빈 노출 표는 빈 절이다.
- **확인:** SparksDictionaryExport 5 — 통과.

### 29.37 EI4c5c 구현(개정 224)

29.34절 c5-D6대로 구현했다. EI4c5가 끝났다.

- **컴파일러:**
  - `TypeFacts::IsDerived`를 TypeChecker에서 TypeFacts로 옮겼다(TypeChecker는 위임한다). 심볼 사이 base 사슬 판정 `SymbolDerives`를 따로 두었다.
  - `TypeFacts::AssetFits(asset, expected)`: 기대 타입이 `Soft<T>`면 T를 본다. 기대 타입이 정해지지 않았으면(NoType) 맞다고 본다. 아니면 에셋 심볼이 T의 심볼에서 파생일 때만 맞다. c5-D4 대조(`CheckAssetLiteral`)도 이 판정을 쓴다.
  - 스펙의 공개 질의 `AssetFits(module, call, index)`는 `Compilation::AssetTypeFits(expected, typeName)`으로 바꿨다. 사전 타입 이름을 EngineType 심볼에서 찾고(선형) 위 판정을 부른다. schema에 없는 이름은 맞지 않는다. 언어 서버는 호출의 `ExpressionType`을 기대 타입으로 넘긴다.
  - `Compilation::LiteralCallKind`가 `Asset`을 `LiteralKind::Asset`으로 낸다.
- **언어 서버:**
  - `LspCompletionSource::Asset`을 더했다. 항목 `detail`은 대표 타입 이름이다.
  - `LspAddAssetPaths`가 사전 `assets` 경로를 접두로 거르고, 타입 판정은 타입 이름마다 한 번만 한다. Asset 자리에서는 이름 사전 순회를 하지 않는다. 사전에 `assets` 절이 없으면 후보가 없다.
  - `T?`는 호출의 기대 타입이 이미 `T`라 따로 풀지 않는다. 기대 타입이 에셋이 아닌 자리(`let n: int = Asset(...)`)는 호출 타입이 정해지지 않아 전부를 낸다. 컴파일 진단이 그 자리를 따로 알린다.
- **시험:**
  - `SparksLsp_LiteralCompletionGolden`의 옛 `Asset` 자리(빈 후보)를 여섯 자리로 바꿨다: `Soft<SoundAsset>`, `DataAsset`과 대소문자 다른 접두, `DataAsset?`, 기대 타입 없음, 스크립트 파생 클래스(조상 에셋은 맞지 않음), 에셋 아닌 기대 타입.
  - `SparksLsp_LiteralCompletionWithoutSection`에 사전 `assets` 절이 없는 Asset 자리를 더했다.
- **확인:** SparksLsp 29, Sparks 417 — 통과.

### 29.38 언어별 판의 칸 키(개정 412)

Localization LZ5d3c 점검(2026-12-18)에서 나온 문제다. `SetAssetCulture` 뒤 AssetManager는 원본 요청을 그 언어의 판으로 바꿔 로드하고, lease의 `Asset()`은 판 id다. bridge는 에셋 값 칸을 `lease.Asset()`으로 잡았다(`AdoptAsset`). 그래서 같은 논리 에셋이 hard 리터럴(원본 id 칸 — 29.32절 c4-D3)과 Load 결과(판 id 칸)로 두 칸이 되었다.

- **c6-D1 칸 키는 원본 id다.** `AdoptAsset`은 `AssetManager::SourceAssetOf(lease.Asset())`(LZ5d4 — 판이면 원본, 아니면 그대로, 로드하지 않는다)로 칸을 찾는다. 칸의 lease는 받은 판 lease 그대로다. 그래서 hard 리터럴과 Load 결과가 한 값이다. `SourceAssetOf` 실패(시작 전·스레드)는 Load 실패로 그대로 올린다.
  - 언어를 바꾼 뒤에도 칸은 원본 키라 값은 같다.
  - 엔진 쓰기(`AssetOfId`)도 받은 id를 `SourceAssetOf`로 바꿔 칸을 찾는다. 그래서 엔진이 판 id를 써도 같은 칸이다. 엔진이 읽는 값(`AssetIdOf`)은 원본 id다. 그래서 저장 값이 언어와 무관하다.
- **c6-D2 언어를 바꾼 뒤의 새 판.** 칸이 옛 언어의 판 lease를 쥐고 있을 때 새 lease가 지금 언어의 판(`ResolveLocalizedAsset(원본)`)이면, `AdoptAsset`이 칸의 lease를 새 lease로 바꾼다. 옛 lease는 놓인다.
  - 그 칸의 모든 값(이미 쥔 값 포함)이 새 판을 가리킨다. 칸은 하나라 값마다 판을 따로 둘 수 없다.
  - 근거: AssetManager 규칙은 "새 요청은 새 판"이다(LZ5d3). 바꾸지 않으면 언어를 바꾼 뒤의 `Load`가 옛 판을 돌려준다. 그때 새로 로드한 판은 바로 놓여 IO만 버린다.
  - 새 lease가 지금 언어의 판이 아니면(언어를 바꾸기 전에 시작한 요청이 늦게 끝남) 칸은 그대로다.
  - `LeaseOf` 포인터는 이 교체(로드 완료) 전까지 유효하다. 부름 안에서만 쓴다.
- **시험:**
  - `ScriptAssets_LocalizedVariantKeepsSourceSlot`
    - 장면: P1의 ko 판이 P3다. 장면은 `AssetScene::AddVariant`로 매니페스트에 판 짝을 더한다.
    - `SetAssetCulture(ko)` 뒤 hard 리터럴 `Asset("/Game/P1")` 칸과 `Load` 결과가 한 칸이다(`AssetCount` 1).
    - 판 P3만 상주하고, 원본 P1은 로드되지 않는다.
    - 엔진이 읽는 필드 값은 P1이다. 엔진이 판 P3을 써도 칸 수는 1이다.
  - `ScriptAssets_LocalizedVariantFollowsCultureChange`
    - ko에서 Load한 칸(P3)이 있는 채로 원문 언어 `en`으로 바꾼다.
    - 그 뒤 다른 component의 Load가 원본 P1을 상주시킨다. 칸은 하나 그대로다.

