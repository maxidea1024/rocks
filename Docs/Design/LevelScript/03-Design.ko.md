# 레벨 스크립트 — LevelScript 설계

[목차](README.ko.md)

## 4. LevelScript 설계

### 4.1 모양

~~~cpp
// World 모듈(WD). 필드 이름·지정자는 ER 4.6절 표기를 따른다.
class Level : public Object {          // ROCKS_CLASS(WorldOnly)
    ROCKS_PROPERTY(ReadOnly, Required) ObjectRefArray<Actor> actors;   // LevelScript Actor도 여기 있다(LD4)
    ROCKS_PROPERTY(ReadOnly) ObjectRef<LevelScript> levelScript;       // actors 안의 그 Actor. 없으면 null
};

class LevelScript : public Actor {     // ROCKS_CLASS(WorldOnly, NotPlaceable)
    // C++ 물리 hook 가상 함수(OnHit·OnBeginOverlap·OnEndOverlap)는 final로 막는다(LD18 — 11.1절).
    // C++ 파생을 허용한다 — 프로젝트 공통 기반(LD20).
};

// 편집 World 전용. 기존 LevelScript가 있으면 간선을 끊고 파괴한 뒤 새 클래스로 만든다. null이면 제거만 한다.
Result<ObjectHandle> World::SetLevelScript(ObjectHandle level, ClassRef<LevelScript> scriptClass) noexcept;
~~~

- **`levelScript`는 ReadOnly PROPERTY다**(ER 4.6절 — World 필드는 모두 ReadOnly, 로드의 staged 쓰기만 허용). 값은 World API `World::SetLevelScript`로만 바꾼다. 이름은 ER 4.6절의 `SetRootComponent`·`SetRelativeTransform`과 같은 꼴이다. UE는 `ULevel::RegenerateLevelScriptActor`가 `SpawnActor`로 새 LSA를 만들고 옛 것을 지운다(`ENG/Private/Level.cpp:5095-5141`). Rocks도 "클래스를 주면 World가 만들고 가리킨다"는 같은 모양이다. 게임 World에서 부르면 `Unsupported`다(LevelScript는 레벨 데이터다).
- `World::SpawnActor`·`SpawnPrefab`은 LevelScript 파생 클래스를 `InvalidArgument`(진단 `LevelScriptSpawnRejected`)로 거부한다. `NotPlaceable` 자체는 편집기 배치 목록 표지일 뿐 실행 중 spawn을 막지 않으므로(UE와 같다) LevelScript의 "레벨당 0 또는 1"(LD5)을 지키려고 World가 따로 막는다.
- **Sparks에서는** `class Stage1 : LevelScript`로 쓴다. Actor 파생이므로 문맥 이름은 `World`·`Session`·`Input`·`Time`이고 자기 자신은 `this`다. `Owner`는 없다(SL 3.4절). hook·`@edit`·`@save`·`@net`·`let` component를 일반 Actor와 똑같이 쓴다. 로직이 커지면 `let`으로 `ScriptableComponent` 여러 개에 나눈다(LD5).
- **core 프로필에 포함한다**(LD13). `LevelScript`는 SL 3.7절의 핵심 엔진 타입(언어 버전 1에 고정)이다.
- **한 클래스를 여러 레벨이 쓸 수 있다**(LD19). 레벨마다 다른 값은 `@edit` 필드로 준다.
- **Outliner·Details**: LevelScript 타입은 Outliner의 일반 Actor 줄에 보이지 않고 Level마다 "레벨 스크립트" 항목 하나로만 노출된다. 그 항목을 고르면 Details에서 `@edit` 값을 편집한다. 이름표 편집·복사·붙여넣기·복제·삭제·이동 명령은 받지 않는다(제거는 "레벨 스크립트 제거" = `SetLevelScript(level, null)`). 새 CLASS 지정자를 만들지 않고 편집기 규칙으로 둔다(UE는 `bEditable = false`·`bActorLabelEditable = false` — 2.2절). 콘텐츠 배치 목록에서 빠지는 것은 UT 7.3절 (e) `NotPlaceable`이 맡는다(LD3).
- LevelScript는 root component가 없어도 된다(Transform이 의미 없다). `ROCKS_CLASS(NoDefaultRoot)`라 Sparks 파생도 기본 뿌리를 받지 않는다. 뷰포트에 기즈모를 표시하지 않는다.

### 4.2 저장과 로드

- LevelScript Actor는 레벨에 직접 배치한 Actor처럼 `Level.actors`에 저장된다. `@edit` 값과 참조도 같은 Actor Record 경로를 탄다. prefab에서 펼친 Actor용 Transient 목록 `spawnedActors`(PF D15)에는 들어가지 않는다.
- **선행 조건**: Sparks 클래스 Actor를 레벨에 저장하려면 스크립트 필드의 동적 schema 등록([Sparks 엔진 연동 요구 목록](../SparksEngineIntegration.ko.md) SE-O3)이 먼저다. 지금 Level 그래프 저장은 생성 타입만 받는다(ER 4.6절 "Level 그래프 저장은 구조 시험용").
- **저장 검증**(레벨 패키지 단계에서 레벨 저장·쿡이 한다, 진단은 4.9절):
  1. `levelScript`가 null이 아니면 `actors`의 원소여야 한다(`LevelScriptNotInLevel`).
  2. `actors` 안의 LevelScript 파생 Actor는 0개 또는 1개이고, 1개면 그것이 `levelScript`여야 한다(`DuplicateLevelScript`).
  3. 레벨에 저장하는 참조 규칙(4.5절 — `CrossLevelReference`, PF D22).
  4. LevelScript는 PrimitiveComponent를 갖지 않는다(`LevelScriptCollider`, LD18).
- **cooked 로드 검증**: 1·2·4를 cooked 레벨 로드도 다시 검사하며 어긋나면 `CorruptPackage`로 레벨 로드를 실패한다. 출시 빌드도 끄지 않는다(SL SD7). UE는 감지·오류 로그·편집기 복구만 하고 저장을 막지 않으므로(2.2절) Rocks가 더 엄격하다.
- 편입 단계(ER 4.6절 레벨 편입 계약)는 `levelScript`를 연결한 뒤 4.3절 순서로 수명 단계를 진행한다.

### 4.3 수명 순서(LD8)

| 시점 | 규칙 |
|---|---|
| 편입(Awake·Enable) | 그 Level의 모든 배치 Actor(직접 배치와 prefab 배치에서 펼친 Actor)가 `FinishSpawning`(OnRegister → Actor OnAwake → Component OnAwake → OnEnable)을 마친 뒤 LevelScript의 `FinishSpawning`을 한다. 그래서 LevelScript의 `on Enable`에서 참조 대상이 이미 활성이라는 것이 결정적으로 보장된다. 저장 때 `enabled`가 거짓인 Actor는 이 "이미 활성" 보장에서 빠진다(Awake만 끝난 상태) |
| Start | 엔진 시작 큐 순서(ER 7.2절)를 따른다. LevelScript가 마지막에 큐에 들어가므로, 같은 프레임에 Start할 준비가 된(`IsReadyToStart`) 활성 배치 Actor들의 Start 뒤에 LevelScript의 Start를 시작한다. 준비가 안 된 Actor나 꺼진 채 기다리는 Actor(`startDeferred`)의 Start는 기다리지 않는다. Start는 시작 순서만 뒤이고 다른 Actor의 Start가 끝나기(준비 대기 — SL SD12)를 기다리지 않는다. 다른 Actor가 준비됐다는 사실이 필요하면 그 Actor의 이벤트로 받는다 |
| 언로드(`DestroyLevel`·World 종료·travel) | LevelScript의 Disable·Destroy가 먼저, 그다음 배치 Actor의 Disable·Destroy다. 레벨 스크립트가 정리 중에 대상 Actor를 읽어도 대상은 아직 살아 있다 |

- 이 순서는 UE를 따른 것이 아니다. UE는 LSA를 특별 취급하지 않아 배열 위치가 순서를 정한다(2.3절).
- Level의 `actors_`는 순서를 보장하지 않는다(ER 7.2절 — 파괴가 끝 원소와 바꿔 떼기). 그래서 "일반 Actor와 같은 배열 순서"(LD8 (나))는 결정적이지 않다.
- 같은 Level 안에서 LevelScript보다 늦게 활성화되는 Actor(실행 중 spawn, 나중에 켠 Actor)는 이 보장 밖이다. 그런 대상은 `T?` 참조와 그 Actor의 이벤트로 다룬다.

### 4.4 파괴와 `levelScript` 간선(LD16)

- LevelScript는 `World::DestroyActor`로 파괴할 수 없다. `InvalidArgument`(진단 `LevelScriptDestroyRejected`)다. Sparks의 `RequestDestroy()`도 같은 규칙이다: World가 요청 때 거부하며(개정 2 — 11.4절, 지연 큐에 넣지 않는다), 그 요청은 무시하고 위치별로 1회 보고한다(fault 아님 — 권한 없는 `@net` 쓰기와 같은 처리, SL 14절).
- LevelScript를 파괴하는 길은 `DestroyLevel`(World 종료·travel 포함)과 편집 World의 `SetLevelScript`뿐이다. 둘 다 파괴 대기에 넣기 전에 `levelScript` 간선을 먼저 끊는다. 그래서 파괴 요청된 Actor를 강한 간선이 붙잡아 회수되지 않는 문제(ER 7.4절 — "DestroyRequested여도 강한 간선이 붙잡으면 회수되지 않는다")가 생기지 않는다.
- 엔진 내부 예외 셋은 같은 규칙(간선을 먼저 끊는다)으로 처리한다: `OnAwake` 실패(ER 7.2절 — 그 Level은 이번 실행 동안 LevelScript 없이 돈다), Registry 우회 파괴의 복구(ER 7.4절 `RepairBypassedObjects` — 계약 위반이므로 `LevelScriptDestroyRejected`를 Error로 기록하고 간선을 끊은 뒤 정리한다), 핫 리로드 R3 재생성(새 instance로 간선을 바꿔 단다).
- fault 격리(SL 8.3절)는 파괴가 아니므로 간선을 유지한다. 격리된 LevelScript는 그 Level이 내려갈 때 Destroy를 1회 받는다.

### 4.5 참조 규칙(LD6·LD7·LD17)

- **필드 형태**: LevelScript의 `@edit` 객체 필드는 `T?`만 허용한다(LD7). LevelScript는 SL 3.2절 "`?` 없는 객체 필드" 허용 목록 (b) "prefab 안의 대상을 가리키는 `@edit` 필드"에 해당하지 않는다(prefab에 들어갈 수 없고, 대상은 레벨 Actor다). 위반은 Sparks 컴파일 오류 S0413이다. 레벨 Actor는 게임 중에 흔히 파괴되므로(적 처치, 부서지는 문) 필수 참조로 두면 참조 하나의 파괴가 LevelScript 전체를 격리시킨다.
- **대상**: 같은 Level에 배치된 Actor와 그 component다. 다른 Level의 객체를 지정하면 저장을 거부한다(`CrossLevelReference`). 레벨 사이 연락은 World 이벤트로 한다(LD10). 편집기의 "참조 추가"도 같은 Level의 Actor에만 켜진다(UE `OnGraphEditorDropActor`와 같다 — 2.2절).
- **World Partition 셀**: 셀 Actor를 가리키는 참조는 일반 규칙을 그대로 따른다 — 영속 Entity 참조(`SoftEntityId`)가 생기기 전에는 셀 사이 참조 저장을 거부하고(SL 4.3절, PF D12), 생긴 뒤에는 그 값으로 저장해 셀이 올라오면 해석된다(SL 7.6절). LevelScript만의 예외를 두지 않는다(6절 선행 조건).
- **prefab 배치가 펼친 Actor**(LD17): 펼친 Actor는 Transient `spawnedActors`(PF D15)에 있어 레벨 저장에 들어가지 않으므로 그 handle을 직접 저장할 수 없다. 레벨에 저장하는 weak 참조가 펼친 노드를 가리키면 Record에는 null로 쓰고 Level의 펼친 노드 참조 행(`expandedReferences`)에 대상을 `SoftEntityId`(펼친 Actor의 파생 Entity ID + 이름 경로)로 둔다. 로드에서 배치를 펼친 뒤 그 값을 풀어 경로 쓰기로 채운다. LevelScript만의 규칙이 아니라 레벨 저장 참조 일반 규칙이며 정본은 PF D22(PF 14.8절)다.

### 4.6 물리(LD9·LD18)

- **엔진 Actor 물리 이벤트**(LD9): 엔진 `Actor`가 이벤트 `TriggerEntered(other: Actor, trigger: PrimitiveComponent)`·`TriggerExited`·`CollisionEntered(other: Actor, hit: HitResult)`·`CollisionExited`를 노출한다. 인자는 같은 이름 hook(`TriggerEnter` 등 — SL 5.1절)과 같다. 다른 객체(LevelScript, 다른 Actor의 component)가 `on X.TriggerEntered(other)`로 받는다.
  - 발행 시점: 같은 PostPhysics 물리 이벤트 batch(SL 5.4절 5단계)에서 그 Actor의 물리 hook을 실행한 다음 발행한다. 발행은 일반 `emit`처럼 큐에 등록되어 같은 스크립트 단계 안에서 전달된다.
  - 비용: Actor마다 delegate 필드를 두지 않는다. SL 5.5절의 지연 할당 이벤트 slot 표에 연결을 두므로 구독이 없는 Actor는 저장소도 발행 비용도 없다(1M Actor 기준 — 물리 bridge는 slot 표가 없으면 바로 건너뛴다).
  - 이름은 과거형이다. hook 이름·`On`+hook·Unity hook 이름은 수명 클래스와 기반 타입의 멤버 이름으로 쓸 수 없기 때문이다(SL 3.1·3.7절).
- **LevelScript의 물리 금지**(LD18): LevelScript는 물리 hook(`on TriggerEnter` 등)을 선언할 수 없고 PrimitiveComponent를 가질 수 없다. 트리거가 필요하면 트리거 Actor를 배치하고 그 이벤트를 받는다(3.6절 (나)).
  - Sparks: 물리 hook 선언은 S0801, `let` PrimitiveComponent 필드는 S0802 컴파일 오류다. 실행 중 추가(full)는 `AddComponent`가 거부한다.
  - C++ 파생: 물리 hook 가상 함수는 `LevelScript`에서 `final`이라 재정의가 C++ 컴파일 오류다. PrimitiveComponent subobject는 만들기 경로(`SetLevelScript`·편입·재생성 — 개정 2, 11.4절)가 거부하고, `World::AddComponent`의 PrimitiveComponent 추가는 `InvalidArgument`, 레벨 저장 검증은 `LevelScriptCollider`다.
  - 근거: UE LSA도 충돌·겹침 이벤트 재정의를 숨기고 Collision 범주를 숨긴다(`LevelScriptActor.h:24` `KismetHideOverrides`·`HideCategories` — 2.2절). LevelScript에 Transform 의미가 없으므로 위치를 갖는 충돌체는 오해만 만든다.

### 4.7 스트리밍·네트워크·핫 리로드·편집 World

| 주제 | 규칙 |
|---|---|
| 영구 레벨·스트리밍 서브 레벨 | 각자 0 또는 1개의 LevelScript를 가진다(LD11). 서브 레벨이 내려가면(`DestroyLevel`) 셀 unload와 같은 정상 종료(Disable → Destroy → Detach)를 타고, 4.3절대로 LevelScript가 먼저다. SL SD20 종료 경로 표와 EIP 20.2절 종료 경로 목록에 서브 레벨 unload를 더한다 |
| World Partition 셀 | 셀은 LevelScript를 갖지 않는다. 메인 레벨의 LevelScript가 셀 Actor를 `T?`로 참조한다(UE도 WP 변환 때 메인 레벨에만 남긴다 — 2.2절). 셀 참조 저장은 4.5절 일반 규칙 |
| Level Instance·prefab | 1차에서는 둘 수 없다(LD11). prefab 본문의 LevelScript 파생 노드는 PF `PrefabUnsaveableNode`로 거부한다. Level Instance(PF D1 (c))를 도입할 때 다시 본다. UE는 Level Instance에 LSA를 허용하고 break만 막으므로 Rocks가 더 엄격하다 |
| 네트워크 | 레벨과 함께 모든 process에 생성되고 항상 관련이다(LD12, UE `bAlwaysRelevant`). 배치 Actor의 네트워크 정체성(서로 대응시키는 ID)은 네트워크 단계가 정하는 배치 Actor 규칙을 따른다 — 지금 EIP 17.1절 NetObjectId는 실행 중 발급뿐이고 영속 Entity Guid가 없다(6절 선행 조건). `@net`·`@rpc`는 Actor 규칙 그대로다. 서버만 할 일은 `HasAuthority` 분기·`@authorityOnly` 이벤트로 한다(SL 14절). 전용 서버에서도 같은 경로로 돈다 |
| 핫 리로드 | 본문 수정은 R1, 필드 추가·변경은 R2, 기반 타입·`let` 구성 변경은 R3(재생성, 필드 값 보존)이다. 일반 Actor와 같고, R3은 `levelScript` 간선을 새 instance로 바꿔 단다(4.4절) |
| 편집 World | 게임 hook은 실행하지 않고 등록과 `Validate`(full)만 실행한다(PF D18) |
| Tryout | 편집 World 복제가 `levelScript` 간선과 `@edit` 참조를 복제본 안으로 다시 연결한다. 이벤트 연결은 실행 중 session이 instance의 Enable에서 만들므로(SL 5.5절) 복제본이 편집기 객체에 결합하는 일이 구조적으로 없다(UE `FixLevelScriptActorBindings`의 패키지 가드가 막는 문제 — 2.2절) |

### 4.8 편집기 진입(LD14·LD15·LD20)

**명령**(EIP 22.1절 편집기 backend 명령, transaction 하나):

- **레벨 스크립트 열기**: Level에 LevelScript가 없으면 아래 규칙의 경로에 템플릿 파일을 만들고(이미 그 경로에 LevelScript 파생 클래스가 있으면 그 파일을 쓴다 — LD19), 컴파일된 클래스를 찾은 뒤(아래 "기다리기") `World::SetLevelScript`로 instance를 만들고 VS Code(또는 Rocks Strata Script Editor)로 연다. 있으면 그 클래스 파일을 연다.
- **레벨 스크립트에 참조 추가**: Outliner에서 Actor를 우클릭해 고르면 언어 서버가 `@edit var <이름>: <타입>?;` 줄을 클래스에 넣고, 에디터가 컴파일된 클래스에서 그 필드를 찾은 뒤(아래 "기다리기") 그 필드에 해당 Actor를 지정한다. `<이름>`은 Actor 표시 이름을 아래 이름 규칙으로 바꾼 것이며 기존 멤버와 겹치면 아래 생성 경로의 충돌 규칙대로 번호 접미(`Door2`)를 붙인다. `<타입>`은 Actor 클래스이고 Sparks에 노출되지 않은 클래스면 노출된 가장 가까운 기반이다. 같은 Level의 Actor에만 켜진다(LD6). UE의 "레벨 BP에 액터 참조 추가"에 해당한다.
- **이벤트 추가**: 같은 메뉴에서 그 Actor 필드 타입의 이벤트(엔진 Actor 물리 이벤트 포함)를 고르면 `on <필드>.<이벤트>(<인자>) { }` 틀을 넣는다. 필드가 없으면 필드와 틀을 편집 하나로 넣는다.
- **레벨 스크립트 제거**: `World::SetLevelScript(level, null)`. 파일은 지우지 않는다.
- **배치 Actor에 컴포넌트 추가**(LD15): 직접 배치 Actor는 `components`에 추가해 레벨에 저장하고, prefab 배치는 override "노드 추가"로 저장한다(PF4 선행). core에서도 된다(실행 중 추가가 full 전용인 것과 다른 일이다 — SL 4.5절).

**언어 서버 채널**(SL 13절): `sparks-lsp`는 VS Code 확장이 표준 입출력으로 띄우는 자식 프로세스라 에디터가 직접 말할 길이 없다. 에디터가 서버를 따로 띄우면 VS Code의 저장하지 않은 내용을 모른다. 그래서 요청은 확장을 거친다.

1. 에디터가 `vscode://rocks.sparks/levelScript/addReference?<JSON>` 또는 `…/addEvent?<JSON>`을 연다. query는 percent-encoding한 JSON 객체 하나다. URI는 마지막에 쓴 창이 받는다. 그 창이 프로젝트의 창이 아니면 확장이 맞는 창으로 넘긴다(아래 "창 고르기").
2. 확장이 서버에 `sparks/levelScript/addReference`·`addEvent`를 요청한다. 서버는 편집·문서 버전·커서 위치 또는 오류 문구로 답하고, 파일을 쓰지 않는다. 적용·저장·커서 이동은 확장이 한다. 파일에 저장하지 않은 변경이 있었으면 저장하지 않고 알린다.
3. 저장하면 일반 증분 컴파일 경로를 탄다.

| 키 | 명령 | 값 |
|---|---|---|
| `uri` | 둘 다 | 레벨 스크립트 파일의 file URI. 네트워크 경로(`\\server\share`)면 서버 이름이 host 자리에 온다(`file://server/share/…` — VS Code와 같은 모양). 서버는 EI13b부터 이 모양을 받는다 |
| `class` | 둘 다 | LevelScript 파생 클래스 이름 |
| `name` | addReference | 필드 이름. 에디터가 컴파일된 클래스를 보고 정한다 |
| `type` | addReference | 타입 이름 |
| `import` | addReference | 타입이 Sparks 클래스일 때 그 모듈 `<패키지>/<모듈 경로>`. 생략할 수 있다 |
| `folder` | 둘 다 | 프로젝트 폴더의 file URI. 받은 창에 파일이 없을 때 넘길 창을 고르는 데만 쓴다. 생략하면 넘기지 않고 오류를 보인다 |
| `field`, `event` | addEvent | 이벤트를 받을 필드와 이벤트 이름. 매개변수 목록은 서버가 이벤트 선언에서 짓는다 |
| `reference` | addEvent | `{name, type, import}`. 필드가 없을 때 필드와 handler를 편집 하나로 넣는다. `name`은 `field`와 같다. 생략할 수 있다 |

- 넣는 자리: 필드는 마지막 `@edit` 필드 뒤, 없으면 클래스 본문의 처음이다. handler는 클래스의 끝이다. 같은 handler가 있으면 편집하지 않고 그 자리로 커서를 옮긴다.
- 저장하지 않은 내용에 같은 이름의 멤버가 있으면 서버는 번호를 붙이지 않고 오류로 답한다. URI는 답을 돌려주지 못하므로 이름을 바꾸면 에디터가 어느 필드인지 알 수 없다.
- 웹 페이지도 이 URI를 열 수 있다. 확장과 서버는 신뢰한 작업 공간 안의 `.spark` 파일이고, `class`가 LevelScript 파생이며, 이름과 타입이 식별자 규칙에 맞을 때만 편집한다.
- VS Code가 아닌 편집기를 쓰면 에디터가 같은 편집 계산(SparksTools의 공개 함수)으로 디스크의 파일을 고친다.

**창 고르기**(LS4d5): VS Code는 `--open-url`과 함께 준 폴더 인자를 쓰지 않는다(1.151.1 `LaunchMainService.start`). 폴더 창을 앞으로 가져오는 실행과 URI를 여는 실행은 프로세스가 둘이라 순서를 정할 수 없다. 그래서 에디터는 URI만 열고 확장이 창을 고른다.

1. 받은 창의 작업 공간에 파일이 있으면 그 창이 처리한다.
2. 아니면 글자만 보고 먼저 거른다: `uri`와 `folder`가 file URI이고, 파일이 `.spark`이며, `path.resolve`한 뒤 파일이 `folder` 안에 있다. 네트워크 경로면 서버 이름을 보이고 사용자가 허락한 뒤에만 디스크를 본다. 웹 페이지가 만든 주소로 그 서버에 로그인 정보가 나가지 않게 한다.
3. 폴더와 파일이 있고 파일이 SparksPackage.json5가 있는 폴더 안에 있으면, 요청을 `globalStorageUri`의 전용 하위 폴더에 남기고 `vscode.openFolder`로 그 폴더의 창을 연다. 이미 열려 있으면 VS Code가 그 창을 앞으로 가져온다. 아무것도 열지 않은 창은 그 자리에서 폴더를 열고, 그 밖의 창은 그대로 둔다. 임시 이름으로 다 쓴 뒤 이름을 바꾼다. 창을 열지 못하면 요청을 거둔다.
4. 창마다 확장이 시작할 때 감시를 먼저 등록하고 폴더를 한 번 읽는다. 작업 공간이 바로 그 `folder` 하나인 창만 요청을 가져간다. 상위 폴더를 연 창이 가져가면 앞에는 빈 창이 남는다. 가져가기는 표시 파일을 새로 만드는 것이고(이미 있으면 실패한다) 한 창만 성공한다. 이름 바꾸기로는 고를 수 없다. Windows에서는 여러 창이 같은 파일의 이름을 바꿔도 모두 성공할 수 있다(2026-12-28 시험으로 확인).
5. 가져간 요청은 URI로 받은 요청과 같은 줄에서 같은 검사를 거치고, 다시 넘기지 않는다. 10분이 지난 요청은 처리하지 않고 지우며 출력 창에 한 줄 남긴다. 신뢰하지 않은 작업 공간에서는 확장이 시작하지 않으므로, 신뢰 창에 답할 여유를 둔 기한이다.

**기다리기**: 에디터는 시간으로 기다리지 않는다. `ShellSparksEditScripts`가 프로그램이 바뀌었다고 알릴 때마다 그 클래스와 필드를 다시 찾고, 있으면 다음 단계로 간다. 알림은 객체 교체 구간이 닫힌 뒤에 오므로 값 지정은 새 transaction이다. 적용이 거부되면 컴파일 오류 때문에 기다린다고 보이고 계속 기다린다. 사용자는 언제든 취소할 수 있다. "레벨 스크립트 열기"가 새 클래스를 기다리는 방법도 같다.

**생성 경로**: `<패키지>/Levels/<레벨 경로 이름>.spark`.

- `<패키지>`는 그 레벨의 콘텐츠 폴더를 소유한 Sparks 패키지이고, 없으면 프로젝트의 기본 스크립트 패키지(Strata "새 스크립트"가 쓰는 패키지 — SL 1.3절)다.
- `<레벨 경로 이름>`은 레벨 에셋의 콘텐츠 루트 기준 경로(폴더 + 이름, 확장자 제외)를 마디마다 Sparks 경로 이름 규칙(SL 3.1절 — 대문자로 시작하는 ASCII 영문자·숫자, `_` 없음, SL 3.4절)으로 바꾼 것이다. 바꾸는 규칙:
  1. 마디를 ASCII 영문자·숫자가 아닌 문자(`_`·`-`·공백·`.` 등)에서 나눈다.
  2. 조각마다 첫 글자를 대문자로 바꾸고 이어 붙인다(`stage_01` → `Stage01`, `forest-night` → `ForestNight`).
  3. 결과가 숫자로 시작하면 `Level`을 앞에 붙인다(`01_Intro` → `Level01Intro`). 참조 추가의 필드 이름이면 `Actor`를 붙인다(`3rd door` → `Actor3rdDoor`).
  4. ASCII가 아닌 글자(한글 등)는 버린다. 버린 글자가 있거나 결과가 비면 명령이 이름 입력 창을 띄우고 변환 결과를 초안으로 채운다(사용자가 고친 이름도 같은 규칙으로 검사한다). 비면 초안은 접두(`Level`)다.
  5. 결과가 Windows 예약 이름(`Con`·`Aux`·`Com1` 등)이면 아래 충돌 규칙으로 번호를 붙인다(`Aux2`, `Com1V2`). Windows는 확장자가 있어도 그 이름의 파일을 만들지 못한다. 충돌 번호를 고를 때도 예약 이름은 건너뛴다.
- **충돌**: 경로 비교는 대소문자를 무시한다(SL 3.4절 — 대소문자만 다른 두 경로 금지, `X.spark`와 폴더 `X/` 공존 금지). 같은 경로에 LevelScript 파생이 아닌 파일이나 폴더가 있으면 마지막 마디에 2부터 가장 작은 빈 번호를 접미로 붙인다. 이름이 숫자로 끝나면 사이에 `V`를 넣어 숫자가 섞이지 않게 한다(`Forest` → `Forest2`, `Stage01` → `Stage01V2`). 참조 추가의 필드 이름 접미도 같은 규칙이다. 클래스 이름은 마지막 마디와 같다. 같은 패키지의 다른 최상위 선언과 이름이 겹치면 같은 접미 규칙을 클래스 이름에도 적용한다.

**템플릿**(EIP 22.3절 기본 카탈로그, Copy 방식): 기반 클래스는 프로젝트 설정 `DefaultLevelScriptClass`(`GameplayClassesSettings::defaultLevelScriptClass` — Project Settings의 Default Classes, UE와 같은 범주. 다른 기본 클래스처럼 도구 이름이나 TypeId 글자로 저장하고, 비면 `LevelScript`)로 고른다(LD20, UE `LevelScriptActorClass` 대응 — 2.2절). core 패키지에서는 Sparks 클래스를 기반으로 쓸 수 없으므로(SL SD27) 프로젝트 공통 기반은 C++ LevelScript 파생으로 둔다. 설정이 Sparks 클래스를 가리키는데 대상 패키지가 core면 명령이 그 이유와 대안(C++ 기반 또는 full 패키지)을 보이고 멈춘다. Sparks 클래스끼리 상속은 full의 `open class`로 한다.

~~~text
// 템플릿 결과 예: Levels/Stage01.spark
class Stage01 : LevelScript {
    on Start() {
    }
}
~~~

### 4.9 진단

로그·진단 문구는 영어다. `ErrorCode`는 기존 것을 쓰고 원인은 진단 이름으로 구분한다(AS 4.6절 형식, PF 3.11절과 같은 꼴).

| 진단 | ErrorCode | 때 | 등록처 |
|---|---|---|---|
| `DuplicateLevelScript` | 저장·쿡: InvalidArgument, cooked 로드: CorruptPackage | `actors`에 LevelScript 파생 Actor가 `levelScript` 말고 또 있다(둘 이상, 또는 `levelScript`가 null인데 하나) | AS 4.6절 |
| `LevelScriptNotInLevel` | 같음 | `levelScript`가 `actors`의 원소가 아니다 | AS 4.6절 |
| `CrossLevelReference` | 저장·쿡: InvalidArgument | 레벨에 저장하는 참조가 다른 Level의 객체, 또는 (영속 Entity 참조 전) 다른 셀의 객체를 가리킨다 | AS 4.6절 |
| `NotPlaceableClass` | InvalidArgument | 편집기 배치 명령(콘텐츠 끌어 놓기·배치 목록)이 `NotPlaceable` 클래스를 받았다 | AS 4.6절 |
| `LevelScriptCollider` | 등록·저장·`AddComponent`: InvalidArgument, cooked 로드: CorruptPackage | LevelScript가 PrimitiveComponent를 가진다 | AS 4.6절 |
| `LevelScriptSpawnRejected` | InvalidArgument | `World::SpawnActor`·`SpawnPrefab`에 LevelScript 파생 클래스 | World 로그 |
| `LevelScriptDestroyRejected` | InvalidArgument(World API)·Sparks는 무시 후 보고·우회 파괴 복구는 Error 기록 | LevelScript 파괴 요청(4.4절) | World 로그 |
| `PrefabUnsaveableNode`(재사용) | Unsupported | prefab 본문에 LevelScript 파생 노드 | PF 3.11절 |
| `PrefabPlacementReferenceOrphaned`(새) | null로 두고 계수(편집기 Warning, cooked Error) | 펼친 노드 참조 행의 대상 노드가 없다(PF D22) | PF 3.11절 |
| S0413 | Sparks 컴파일 오류 | LevelScript의 `@edit` 객체 필드에 `?`가 없다 | SL 8.1절 |
| S0801 | Sparks 컴파일 오류 | LevelScript가 물리 hook을 선언했다 | SL 8.1절 |
| S0802 | Sparks 컴파일 오류 | LevelScript가 `let` PrimitiveComponent 필드를 선언했다 | SL 8.1절 |

S 코드 메시지 예:

~~~text
Levels/Stage1.spark:5:21: error S0413: Object fields of a LevelScript must be optional.
    @edit var GateDoor: Door;
                        ^^^^
  Level actors can be destroyed during play, so a LevelScript reads them through 'T?'.
  fix: @edit var GateDoor: Door?;

Levels/Stage1.spark:12:5: error S0801: A LevelScript cannot declare physics hooks.
    on TriggerEnter(other: Actor) {
    ^^^^^^^^^^^^^^^
  A LevelScript has no colliders. Place a trigger actor and handle its event.
  fix: on GateTrigger.TriggerEntered(other: Actor) { … }
~~~
