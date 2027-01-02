# World 편집 기반 — 객체 영속 ID와 필드 편집 경로

기준일: 2026-12-27 · 개정 14 · 상태: **구현 중**(결정 WE-D1–WE-D19 권장안, 교차 검증 1회·에셋 세션 리뷰 1회 반영 — 8장). WE1a·WE2·WE3a·WE3b 구현.

에디터(Rocks Strata)가 World를 편집하려면 세 가지가 먼저 있어야 한다. 편집 명령·Transaction·저장이 객체를 가리킬 **영속 ID**(Strata 선행 SP-WD1), Inspector·undo가 World 필드를 쓸 **편집 경로**(SP-WD2), World를 에디터 패키지로 저장하고 다시 여는 **레벨 패키지**(SP-AS2)다. 이 문서는 앞의 둘을 정하고, 레벨 패키지의 World 쪽 몫은 요구와 순서만 적는다(패키지 형식은 [에셋 시스템](AssetSystem/README.ko.md) 쪽과 함께 따로 쓴다). 담당: 에디터 세션(2026-12-02 사용자 결정 — 맡을 세션이 없던 항목).

| 항목 | 내용 |
|---|---|
| 기준 문서 | [Rocks Strata](RocksStrata/README.ko.md) 8.5절·15장 · [엔진 런타임](EngineRuntime/README.ko.md) 4.6·14·23·29장 · [객체 기반](ObjectFoundations.ko.md) 1.1절(Outer·이름) · [프리팹](Prefab/README.ko.md) 3.4절·D1·D12·D15·D22 · [변경 통지](ChangeNotification.ko.md) CN-D10·CN-D13·CN-D14·CN-D19·CN5 · [전체 계획](EngineImplementationPlan.ko.md) 20.3·22.1·22.6절과 957행(SoftEntityId) |
| UE 기준 | 5.8.4 `release`(commit `f45729c0b6f0`). 경로는 `Engine/Source/` 기준 |
| 식별자 | 결정 WE-D1–WE-D19, 단계 WE1–WE4 |

## 1. 지금 상태

| 항목 | 상태 | 근거 |
|---|---|---|
| 소유 관계 | World → Level(RootRef) → Actor(Level `actors` 강한 간선) → Component(Actor `components`). Entity 클래스는 없다 | `World/World.h:257-258`, `Level.h:15-18` |
| World 종류 | `WorldKind{Game, Editor, Tryout, Preview, Inactive}` — 편집 World 표지가 이미 있다 | `WorldTypes.h:62-73` |
| 실행 중 식별 | `ObjectHandle{registry, slot, generation}` — 영속 값이 아니다 | `Object/ObjectHandle.h:11-21` |
| Outer·이름 | 생성 때 정하고 바꿀 수 없다(Rename·Outer 변경은 넣지 않는다 — 객체 기반 결정 2). 이름은 Outer 안에서 대소문자 무시로 유일 | `ObjectFoundations.ko.md:30-35, 941` |
| Actor·Level의 Outer·이름 | 없다(`transaction.Create<Actor>(type)`). Level의 `name`은 Registry 이름이 아니라 String 필드 | `WorldActors.cpp:73`, `WorldLevels.cpp:49` |
| Component의 Outer·이름 | Outer = Actor, 이름 = `<타입>_<n>`(Actor·타입마다 올리는 다음 번호에서 빈 첫 n — 같은 타입은 회수된 번호를 되쓰지 않음, Prefab 10.7절), 선언 subobject는 필드 이름. `AddComponent`는 이름을 받지 않고, 파괴를 요청한 Component의 이름은 회수 전까지 점유된다 | `World.h:602-605`, `WorldComponents.cpp:47-56` |
| Actor 파괴 | 요청 뒤 프레임 끝까지 미뤄진다 | `World.h:292-294` |
| Actor·Component Guid | 없다. 프리팹이 "Actor 영속 Entity Guid"를 선행으로 적었다(Unpack·PF7) | `Prefab/04:183`, `Prefab/05:47` |
| 영속 참조 | `SoftObjectRef` = AssetId + 패키지 안 객체 경로. World 객체용 `SoftEntityId`는 계획만(EIP 957행, 프리팹 D12는 그때까지 원형 밖 World 참조 저장을 거부) | `SoftObjectRef.h:10-35` |
| World 필드 쓰기 | `tickSettings`(Actor·Component)만 쓰기 가능하고 나머지는 `ReadOnly`. `ROCKS_SETTER`는 엔진 0건. setter 없는 ReadOnly 필드의 값·경로 쓰기는 `Unsupported`·`PropertyPathError::ReadOnly`(예외: staged 로드, undo 되쓰기) | `Actor.h:372`, `Component.h:247`, `SceneComponent.h:413-432`, `RuntimeTypeOps.cpp:361-363`, `PropertyPathRunner.cpp:91, 752-753` |
| 변환 전파 | `SetRelativeTransform` → `MarkDirty`(자손까지) → `NotifyTransformUpdated` → Render 시스템 상태 dirty, `OnTransformUpdated`(물리 `SetBodyTransform`), `UpdateOverlaps`. 변경 통지(CN)는 쓰지 않는다. `CheckMovable`은 Game·Tryout World에서만 Static 이동을 막는다(편집 World는 지금도 옮길 수 있다) | `SceneComponent.cpp:47-75, 173-195`, `PrimitiveComponent.cpp:1383-1401` |
| Mobility | `SetMobility`는 Movable로 바꿀 때 자식에도 직접 쓴다 | `SceneComponent.cpp:404-427` |
| Guid 발급 | Core `TryNewGuid()`(OS 난수 UUID v4, 실패하면 `Unsupported`) | `Core/Guid.h:22-24` |

### 1.1 UE 5.8의 방식(대조)

- 액터는 에디터 전용 `ActorGuid`(`Actor.h:1088-1105` — `NonPIEDuplicateTransient`·`TextExportTransient`·`NonTransactional`)와 경로·이름 두 축이다. GUID는 Spawn 때 새로 만들고(`LevelActor.cpp:705-722` — `OverrideActorGuid`로 이어받기 가능), 로드 때 유지, PIE가 아닌 복제에서 새로 만든다(`Actor.cpp:1003-1021`, `PPF_Duplicate` 처리). 붙여넣기는 T3D에 GUID가 실리지 않아 새 GUID다. World Partition은 GUID로 액터 설명을 찾는다(`WorldPartitionActorDesc.cpp:123-124`). 쿠킹은 에디터 속성을 빼지만 `FActorInstanceGuid`가 GUID를 따로 쓴다(`Actor.cpp:1047-1050`).
- 레벨 인스턴스끼리 ActorGuid는 같고(`Actor.h:1090`), 인스턴스 GUID는 `FGuid::Combine(LevelInstanceGuid, ActorGuid)`다(`ActorInstanceGuids.cpp:96-105`).
- 컴포넌트는 GUID가 없고 Outer(액터)와 이름으로 식별한다.
- Transaction은 `FPersistentObjectRef`(루트 객체 + 이름 사슬)로 객체를 붙잡고, 삭제한 액터는 GC에서 지켜 둔 같은 객체를 되살린다(`TransactionCommon.cpp:10-145`, `EditorTransaction.cpp:871-878`).
- 변환 필드는 private이고 디테일 패널은 `SetRelativeLocation`을 거친 뒤 `PostEditChangeProperty`로 렌더·물리를 갱신한다(`SceneComponent.cpp:661-705`, `ComponentTransformDetails.cpp:1503-1562`).

## 2. Entity 영속 ID(SP-WD1)

### 2.1 `entityGuid`

- Actor에 `entityGuid`(`Guid`) 필드를 둔다(WE-D1). 이름은 전체 계획의 `SoftEntityId`·프리팹의 "영속 Entity Guid"와 맞춘다. **Actor 하나 = Entity 하나**다.
- **에디터 전용이 아니다**(WE-D2). 셀 사이 영속 관계(EIP 957행), 세이브게임·외부 참조·네트워크가 쓰는 프리팹 파생 Entity ID(프리팹 3.4절)가 실행 중에도 이 값을 쓴다. 일반 리플렉션 필드로 저장·쿠킹되고 세이브게임에 실린다. 리플렉션 안정 ID는 `ids add --field`로 등록한다.
- `ReadOnly`, setter 없음 — 편집기·스크립트가 바꾸지 못하고 Transaction 값 기록 대상이 되지 않는다(Rocks에는 UE `NonTransactional` 플래그가 없다 — 이 둘로 대신한다). 구조 기록(삭제·다시 만들기 — Strata ST4c)은 `entityGuid`를 함께 담는다.
- 복제 표지(`NonTryoutDuplicateTransient`)는 달지 않는다(WE-D4 — 에셋 Duplicate가 그 필드를 0으로 써서 복제한 레벨이 편입에서 거부되기 때문이다). 복제 뒤 새 값은 2.2절의 다시 발급 단계가 준다.

### 2.2 발급

| 경우 | 값 | UE 대응 |
|---|---|---|
| Spawn(`SpawnActorDeferred`·`SpawnActor`) | `SpawnParams::entityGuid`가 있으면 그 값, 없으면 새 무작위 Guid. 발급 실패(`TryNewGuid` `Unsupported`)는 Spawn 실패다 | `OverrideActorGuid` · `FGuid::NewGuid()` |
| 레벨 로드(편입 — `AdoptLevel`, 레벨 패키지) | 저장된 값 유지 | Serialize 유지 |
| 저장된 값이 없음(옛 데이터) | 거부 — `CorruptData`와 원인 로그(WE-D3) | 경로 기반 결정적 GUID로 보충 |
| 편집 복제·붙여넣기·Duplicate 명령(메모리 그래프가 있는 경우) | 복제한 그래프의 Actor마다 새 무작위 Guid — 복제 기능이 복제 뒤 `ReissueEntityGuids(그래프)`를 부른다. 같은 그래프 안의 Entity 참조도 대응표로 고친다(2.5절 — WE-D4) | `PPF_Duplicate`의 `NewGuid`, 붙여넣기의 `TextExportTransient` |
| 레벨 에셋 복제(`EditorPackageSet::Duplicate`) | 쓰기 시점 결정적 변환 `DeriveGuid(World::DuplicatedEntityDomain, 새 AssetId, entityGuid)`(`"Rocks.World.DuplicatedEntity.v1"`). 에셋 Duplicate는 원본 메모리 그래프를 두고 writer 복제 옵션으로 새 파일을 쓰므로 `LevelAsset` 복제 hook이 본문을 임시 Registry로 읽어 바꾸고 다시 인코딩한다(레벨 패키지 4.2절, LP-D10). Guid 바꾸기와 같은 Level 참조 고치기는 `RemapEntities`(레벨 패키지 6.10절 — 메모리 복제의 `ReissueEntityGuids`와 공용)다(WE-D17) | Duplicate의 `NewGuid` |
| Tryout 복제 | 유지(Tryout World 안에서 원본과 같은 ID — 원본 대응표·Apply Simulation Changes가 쓴다). Tryout 복제 기능이 생길 때(Strata ST10) 시험한다 | PIE 복제 유지 |
| 액터 교체(클래스 바꾸기)·삭제 undo로 다시 만들기 | 옛 값을 `SpawnParams::entityGuid`로 이어받음 | 교체·재인스턴싱의 `OverrideActorGuid` |
| 프리팹이 펼친 Actor | `DeriveGuid(PrefabInstanceGuid, PrefabNodeAddress)`(프리팹 3.4절 — 저장하지 않고 펼칠 때마다 같은 값) | `FActorInstanceGuid` 결합 |
| 프리팹 원형 편집 World의 Actor | 원형 인코딩·override 비교에서 `entityGuid`를 뺀다(WE-D13 — 원형 노드의 정체성은 `NodeGuid`다. 빼지 않으면 무작위 값이 원형 본문에 들어가 인스턴스마다 override가 생기고 저장마다 byte가 바뀐다) | — |
| 프리팹 Unpack | 그 시점의 파생 값을 필드에 굳혀 저장(프리팹 PF7의 선행이 이것이다) | — |
| 쿠커가 만드는 Actor | 결정적 값 — `DeriveGuid("Rocks.World.CookedEntity.v1", 원본 Actor entityGuid, 생성기 안의 키)`(쿡 순서와 무관 — WE-D11) | cook 커맨들릿의 `NewDeterministicGuid(PathName)` |
| 네트워크 복제로 받는 Actor | 서버 값을 `SpawnParams::entityGuid`로 받는다(클라이언트가 따로 발급하지 않는다 — 네트워크 단계 스펙이 받는 자리를 정한다) | — |

- `DeriveGuid`는 Core 층 공용 결합 함수다(`ContentHashing/DeriveGuid.h` — 프리팹 3.4절 형식: 도메인 문자열 + 길이 접두 입력). 해시는 Core 내부 콘텐츠 해시(BLAKE3 — [콘텐츠 해시](ContentHash.ko.md))다(WE-D14). 프리팹 3.4절의 SHA-256 문장은 같이 고친다.
- **영속 계약**: 파생 ID는 세이브게임·네트워크에 실린다. 해시 알고리즘·입력 형식·도메인 문자열을 바꾸는 일은 형식 판 변경이다 — 새 `.vN` 도메인을 쓰고 옛 도메인 값은 그대로 읽힌다(WE-D18). 쿠커 파생 Actor의 "생성기 안의 키" 규칙을 바꾸면 그 쿠킹 처리기의 정체성 버전을 올린다.
- **발급 비용:** 게임 World의 Spawn마다 OS 난수 호출이 든다. WE1에서 Spawn 비용을 재고, 의미 있으면 Core에 OS 시드 기반 빠른 Guid 생성기를 더한다(기능 모듈에 따로 만들지 않는다).

### 2.3 유일성·찾기·레벨 인스턴스

- World는 **Entity ID → Actor handle** 색인을 둔다(WE-D5). 조회 `World::FindActorByEntityId(Guid) → ObjectHandle`(없으면 빈 handle).
- **Entity ID**는 단독 편입·Spawn이면 `entityGuid` 그대로, 레벨 인스턴스로 편입하면 `DeriveGuid(levelInstanceGuid, entityGuid)`다(WE-D15 — UE `ActorInstanceGuid`와 같다). 같은 레벨 패키지를 여러 번 두는 정상 경우(레벨 인스턴스, 프리팹 D1 후속)가 이것으로 겹치지 않는다. `AdoptLevel`에 선택 인자 `levelInstanceGuid`를 둔다. 필드 `entityGuid`는 저장 값 그대로이고, Entity ID는 Actor 장부에 둔다(`Actor::EntityId()`).
- 같은 Entity ID가 둘이면: Spawn은 `AlreadyExists`(살아 있는 Actor를 덮어쓰지 않는다), 편입은 그 Level 전체를 거부하고 겹친 값·두 Actor를 로그로 남긴다(인스턴스 Guid 없이 같은 레벨을 두 번 편입하는 실수를 드러낸다 — 조용히 새로 발급하지 않는다, WE-D3).
- **색인 제거 시점:** 파괴 **요청** 때 뺀다(파괴는 프레임 끝까지 미뤄지지만, 같은 ID로 다시 만들기 — 삭제 undo·Unpack 되돌리기 — 가 그 사이에 오면 `AlreadyExists`가 되면 안 된다). Spawn 실패 되감기, `AdoptLevel`의 실패 Actor 정리, `DestroyLevel`, World 종료도 색인에서 뺀다.
- Tryout World는 별도 World라 색인이 따로다. Guid 0은 어느 Actor도 갖지 않고, 빈 값 조회는 빈 handle이다.
- Level 레코드는 편입 때 받은 `levelInstanceGuid`를 기억한다(단독 편입·`CreateLevel`은 빈 값). 같은 레벨 패키지 안 참조를 레벨 인스턴스에서 풀 때 원래 값과 이 값으로 Entity ID를 계산해 World 색인 하나로 찾는다(2.5절 — 색인을 둘 두지 않는다).

### 2.4 Component와 그 밖의 객체

- Component는 따로 Guid를 두지 않는다(WE-D6 — UE와 같다). World 안의 식별은 **(Actor Entity ID, Actor 아래 객체 경로)**다. 이름은 생성 뒤 바뀌지 않으므로 경로가 안정하다. 프리팹 3.4절이 Component 노드에도 주는 파생 Entity ID는 프리팹·세이브게임·네트워크가 계산해 쓰는 값이고, World 색인은 Actor만 넣는다(두 문서가 같은 말을 하도록 프리팹 쪽에 이 관계를 적는다).
- **이름 지정 생성(복원용):** 삭제한 Component를 undo로 다시 만들면 지금 `AddComponent`는 `_1` 같은 다른 이름을 줘서 경로가 깨진다. 구조 기록 복원용 API를 둔다 — `World::RestoreComponent(actor, snapshot, imports, hold, position)`([Strata 17.7절](RocksStrata/17-StructuralChanges.ko.md)): 스냅샷을 붙잡은 슬롯에 같은 이름·handle로 되살려 기록 위치에 넣는다. 이름이 점유돼 있으면 `AlreadyExists`다. hold 오버로드로 파괴한 Component의 이름은 정리 끝에 놓는다(`DestroyComponent(component, hold)`). 일반 편집의 Component 추가는 지금처럼 `<타입>_<n>`이다.
- 한계: 삭제한 Component 자리에 사용자가 같은 타입을 새로 더하면 같은 이름을 받을 수 있어 옛 영속 참조가 새 Component로 풀린다(UE도 같다).
- Level은 Entity가 아니다. Level의 영속 식별은 레벨 패키지의 AssetId다(4장, WE-D12).

### 2.5 참조 형식

| 형식 | 내용 | 쓰는 곳 |
|---|---|---|
| `EntityRef` | `{entity, subPath}` — `entity`는 Entity ID 또는 같은 Level 안 원래 값(아래 범위 규칙), `subPath`는 Actor 아래 객체 경로(비면 Actor 자신) | 편집 명령(전체 계획 22.1절 `actorGuid`·`componentGuid` 자리), Transaction 구조 기록(ST4c), Strata 선택 집합 저장, 프리팹 D12의 원형 밖 World 참조 |
| `SoftEntityId` | `EntityRef`와 같은 값 + 리플렉션 값 형식(저장·쿠킹되는 약한 참조, 안정 ID는 `ids add --type`) | 셀 사이 영속 관계(EIP 957행), 레벨 스크립트·게임 데이터의 World 객체 참조 |

- **범위 규칙**(WE-D19 — 레벨 인스턴스): 저장되는 참조 값은 참조하는 객체(필드 주인)가 속한 Level을 기준으로 해석한다.
  - 대상이 **같은 Level**에 있으면 대상의 원래 값(`entityGuid`)을 쓴다. 그래서 같은 레벨 패키지를 인스턴스로 여러 번 편입해도 패키지 안 참조는 그 인스턴스 안의 Actor로 풀린다.
  - 대상이 **다른 Level**이면 대상의 Entity ID(인스턴스 결합 값)를 쓴다. 중첩 인스턴스는 편입이 결합 사슬을 한 Guid로 계산해 두므로(바깥부터 `DeriveGuid`를 거듭) 형식은 같다.
- 풀기: `World::Resolve(const EntityRef&, ObjectHandle referrerLevel) → ObjectHandle` — 먼저 그 Level의 인스턴스 Guid로 결합한 Entity ID를 찾아 그 Level의 Actor면 그것을, 아니면 값 그대로 World Entity ID 색인을 찾고 `subPath`를 `FindChild`로 내려간다. 상주하지 않으면 빈 handle(약한 풀기 — EIP 957행). 편집 명령·Transaction 기록처럼 Level 문맥이 없는 값은 늘 Entity ID로 만들고 `referrerLevel` 없이 푼다.
- 만들기: `World::MakeEntityRef(ObjectHandle target, ObjectHandle referrerLevel = {}) → Result<EntityRef>` — 위 범위 규칙대로 값을 고르고, Actor 아래 객체면 가장 가까운 Actor까지 올라가며 경로를 만든다. World 밖 객체·Level은 `InvalidArgument`.
- **다시 매기기와 참조**: `ReissueEntityGuids`(메모리 그래프)는 옛 값 → 새 값 대응표를 만들고, 그 그래프 안의 `SoftEntityId`·`EntityRef` 값 중 대응표에 든 것을 함께 고친다. 레벨 에셋 복제도 같은 다시 매기기 함수(`RemapEntities` — 레벨 패키지 6.10절)를 쓰고 새 값 함수만 결정적이다(2.2절). 대응표에 든 값(같은 Level 안 원래 값과 펼친 프리팹 노드의 파생 값)만 고치고 다른 Level의 Entity ID는 그대로다. 서로 가리키는 두 Actor를 복제하면 새 쌍끼리 풀린다(WE2 시험).
- **패키지 의존**: `SoftEntityId`는 패키지 정보를 담지 않는다(형식 그대로 — WE-D10). 다른 Level 값의 대상 레벨은 레벨 패키지의 `LevelAsset.entityLevels` 표가 담는다(Soft 의존, 정체성 아님 — [레벨 패키지](LevelPackage/04-CookDuplicateReferences.ko.md) 4.4절, LP-D9). UE 액터 Soft 경로가 맵 패키지 경로를 담아 쿠킹이 따라가는 것과 같은 효과다.
- **형식 하나**: 레벨 패키지 안 World 객체(WorldOnly)를 `SoftObjectRef`(AssetId + 객체 경로)로 가리키는 일은 MetaCompiler가 형식으로, 모든 에셋 저장(`EditorPackageSet` 저장 단계)과 쿠커가 값으로 거부한다(`WorldObjectSoftReference` — 레벨 패키지 4.3절, LP-D8). 인스턴스가 여럿이면 경로 참조는 모호하고, 같은 Actor에 참조 형식이 둘이 되지 않게 World 객체 참조는 `SoftEntityId`만 쓴다.
- 셀 사이 참조 거부(엔진 런타임 4.6절 레벨 저장 검증 (b), 레벨 스크립트 LD6)는 `SoftEntityId`가 생기면(WE2) 그 형식의 참조를 허용하도록 바뀐다 — 그 문서 개정은 WE2와 함께 한다.

## 3. 필드 편집 경로(SP-WD2)

### 3.1 규칙

변경 통지 CN5의 "World 필드 setter"(World 세션 몫 — 이 문서가 맡는다)를 다음 규칙으로 한다.

1. **ReadOnly는 그대로, setter를 더한다**(CN-D14). 편집할 World 필드마다 `ROCKS_SETTER`를 선언한다. 리플렉션·경로 쓰기·`EditField`가 setter를 지난다(setter가 있으면 ReadOnly를 무시하고 setter로 보낸다 — `RuntimeTypeOps.cpp:196-199`). undo는 setter를 지나지 않고 상자를 되쓴 뒤 `Apply`만 부른다(CN-D19, `PropertyPathRunner.cpp:750-753`) — 그래서 부수 효과는 `Apply`에 둔다.
2. **통지 지점 하나**(WE-D7·WE-D16): setter를 단 World 필드는 통지 필드(`Notify`)다. 실행 중 API(`SetRelativeTransform` 등)는 자기 검사(비유한 값·Mobility) 뒤 **생성 setter를 부른다** — 실행 중 이동도 같은 통지·`Apply`를 지나고, 부수 효과 코드가 둘로 갈리지 않는다(CN-D10의 통지 지점 하나).
3. **`Apply`의 부수 효과 — 미룬 편집 효과**(WE3a·WE3b 구현): `Apply`는 쓰기 Borrow와 통지 묶음 안에서 돈다(`PropertyPathRunner.cpp:1358-1366`). 그래서 다른 객체·사용자 콜백(자손 전파, Render 상태 dirty, `OnTransformUpdated`·`OnVisibilityChanged`, `OnEnable`·`OnDisable`, Tick 다시 등록)을 바로 부르지 않고 **미룬 편집 효과**로 둔다.
   - 객체마다 대기 비트(`EditEffect` — `Transform`·`AbsoluteFlags`·`Visibility`·`Enabled`·`Ticks`·`ActorCollision`, 컴포넌트가 스스로 다시 만드는 일의 `Rebuild`(EngineRuntime 24.3.10·27.9절), `Navigation`, 모양 크기의 `Geometry`, 렌더에 보내는 값의 `Render`, Actor·Component의 `ROCKS_NATIVE` 필드)를 둔다. `Apply`는 그 비트가 꺼져 있을 때만 켜고 World 대기열(`World::QueueEditEffect`)에 handle을 넣는다. 같은 객체를 여러 번 바꿔도 한 번만 들어간다.
   - `World::FlushDeferredEditEffects`가 대기열을 앞에서부터 돌며 객체의 비트를 꺼내 지우고 효과를 한다: 변환 전파(`AbsoluteFlags`면 깨끗한 표시를 먼저 지워 자손까지 다시 dirty), 가시성(Render 상태 dirty·`OnVisibilityChanged`), 모양 크기(`SceneComponent::OnGeometryEdited` — [엔진 런타임](EngineRuntime/24-ComponentData/24.3-Primitives.ko.md) 24.3.6절), 렌더에 보내는 값(`Render` — Render 상태 dirty만), 활성(`World::SetActorEnabled`·`SetComponentEnabled` — 지금 필드 값으로), Tick 설정(남은 등록은 phase·priority·interval을 제자리에서 고치고 — 순번·의존을 지킨다, 실행 중 API `SetTickPhase` 등과 같은 결과 — 꺼진 hook은 풀고 켜진 hook은 등록, 제자리 setter가 없는 `tickWhenPaused`가 바뀐 hook만 다시 등록), Actor의 내비 값(가상 `Actor::OnNavigationValuesEdited` — `NavModifierVolume`처럼 navmesh에 드는 Actor 필드가 `Apply = "OnNavigationValueAssigned"`를 단다. 컴포넌트의 `Rebuild`와 `Navigation`은 가상 `Component::ApplyEditEffects`가 맡는다). 활성은 적용 직전 필드 값을 읽는다(앞 효과의 사용자 콜백이 바꿨을 수 있다). Tick하지 않는 편집 World는 호스트가 장면을 그리기 직전 프레임마다 `World::UpdateEditorFrame`으로 부르고(Rocks Strata 37.14절 4b STD232 — 명령마다 부르지 않는다), Tick 시작에서도 돈다. 처리 중 다시 쌓인 항목도 같은 호출에서 돈다. 대기열에 넣지 못하면(할당 실패) Warning을 남기고 비트를 그대로 둔다. 다음 flush가 World의 Actor와 Component를 모두 훑어 비트가 켜진 것을 처리한다(엔진 런타임 44.13절). 효과를 버리면 값과 상태가 갈라진다.
   - **실행 중 API**는 setter를 부르기 **전에** 효과를 쥔다(`HoldEditEffect`) — `Apply`가 대기열에 넣지 않고, setter 뒤 그 객체의 효과를 바로 한다(실행 중 이동마다 대기열이 자라지 않는다). 쥔 표시(`heldEditEffects_`)는 대기 비트와 따로이고 setter 하나의 `Apply` 한 번에만 쓴다: `Apply`가 부른 `DeferEditEffect`가 그 표시를 끄고 돌아온다. 그래서 뒤따르는 통지 안에서 관찰자가 같은 객체의 다른 필드를 편집하면 그 효과는 평소처럼 미뤄진다(전에는 비트 하나를 함께 써서 그 편집의 효과가 사라졌다). setter 여럿을 이어 부르면 setter마다 다시 쥔다. 지금 동작(같은 값이어도 전파 — `SetRelativeTransform`·`SetAbsolute`)은 그대로다. 값이 쓰였으면(setter가 대입 뒤 통지에서 실패해도 — 통지 게시 구간의 Busy) 효과를 하고 대기 비트까지 끈 뒤(`TakeEditEffect`) 그 오류를 돌려준다. 이때 효과는 인자가 아니라 필드의 지금 값으로 한다 — 통지 안에서 다시 바뀌었을 수 있다. 쓰이지 않았거나 효과 전체를 하지 않는 API는 쥔 표시만 놓는다(`ReleaseEditEffect` — 편집이 미뤄 둔 비트는 그대로다)(가시성은 값이 그대로여도 미뤄 둔 효과가 있으면 지금 한다).
   - 비트를 쓰지 않는 필드(`tags`·`componentTags`·Level `name`)는 `Apply`가 없다. 태그 실행 중 API(`AddTag`·`RemoveTag`·`SetTags`)는 제자리에서 바꾼 뒤 `NotifyChanged`로 같은 통지를 낸다(사본을 만들지 않는다 — CN-D9 코드 통지). Tick 설정 실행 중 API(`SetTickPhase`·`SetTickPriority`·`SetTickInterval`)는 등록을 직접 고친 뒤 setter로 필드를 쓰고 `Ticks` 비트를 켜지 않는다(편집이 미뤄 둔 비트는 그대로 둔다).
   - **한계**: 편집 경로의 태그 쓰기(`AssignTags`)는 실행 중 API의 토큰 검사(None·중복·다른 pool)를 지나지 않는다(리플렉션 Name 값은 같은 Registry pool에서 온다). 필드 단위 검사 hook(4항)이 생기면 그것으로 막는다.
4. **값 검사**(WE-D8): 생성 setter는 값을 거부하지 못하고(CN-D13), 값 형식의 `Validate` hook은 setter 쓰기뿐 아니라 decode·JSON에서도 돈다(CurveData 9.1절). 그 형식의 모든 필드에서 거부해도 되는 값만 `Validate`로 거부한다(선례 `CoreValueTypes.h` FrameRate). Transform은 무효 값을 경고와 함께 받아 저장하는 필드가 있으므로(convex 요소 transform — PhysicsModule 7.1.30절 PH6e3b, `StaticMeshCookTests.cpp` `StaticMeshCook_PhysicsSkipsAndTransformWarning`) `Validate`를 두지 않는다. `relativeTransform` 편집 경로는 무효 값(`Transform::IsValid` 아님)을 받고, 미룬 Transform 효과를 적용할 때(`SceneComponent::ApplyEditEffects` — 다음 Tick·`FlushDeferredEditEffects`) 그때 값이 무효면 경고 로그를 한 번 남긴다(개정 9 — 멤버 경로 여럿을 잇달아 쓰는 편집의 중간 값은 경고하지 않는다: Strata 29장 ST6d2b의 quaternion 네 멤버 쓰기는 중간 값이 비정규 회전이다). UE 5.8.4(`f45729c0`)도 같다: `SceneComponent.cpp:1735-1745` `SetRelativeLocationAndRotation`은 NaN·비정규 회전을 진단 로그로만 알리고 받는다. 실행 중 API `SetRelativeTransform`은 지금처럼 InvalidArgument로 거부한다. `BeforeEdit`(새 값이 실리지 않는다 — `EditChange.h:74-93`)에는 상태 검사만 둔다. 필드 단위 거부가 필요해지면 setter 쪽 필드 검사 hook을 따로 정한다(형식 hook으로 넓히지 않는다).
5. **Mobility·World 종류·파괴 요청**: 파괴 요청된 Actor·Component의 편집은 `BeforeEdit`가 Destroyed로 거부한다(실행 중 API와 같다 — Component의 검사를 파생 `BeforeEdit`가 먼저 부른다). 편집 World(`WorldKind::Editor`)에서는 Static 객체도 옮길 수 있다(지금 `CheckMovable`과 같다). Tryout·게임 World에서 편집 경로(`EditObjects` — 편집 빌드)로 Static을 옮기면 `BeforeEdit`가 거부한다. 편집 빌드가 아닌 경로 쓰기는 실행 중 API 규칙(2항 — 검사 뒤 setter)을 따르므로 같은 결과다.
6. **setter를 둘 수 없는 필드**: Registry 참조 필드(Level `actors`, Actor `components`·`rootComponent`)는 setter가 금지다(CN-D14). 이 필드와 부착 관계(`attachParent`·`attachSocket` — 순환 검사·transform 보존이 setter 계약에 맞지 않는다, WE-D9)는 구조 명령으로 바꾼다. `mobility`는 setter와 `Apply`를 달되(되돌리기가 값을 쓸 때도 시스템 상태를 다시 만든다), 값 명령 `SetProperty`가 부모와 자식의 값을 함께 맞춘다(개정 14, 아래). 구조 명령(Strata ST4c)은 영향받는 모든 객체를 같은 Transaction에 기록한다.
   - **Mobility를 쓸 때**(UE `UpdateAttachedMobility`): 부모는 자식보다 더 움직일 수 없다. Movable이면 자손을 모두 Movable로 한다. Stationary면 Static인 자손을 Stationary로(스태틱 메시는 Movable로), Movable인 조상을 Stationary로(스태틱 메시는 Static으로) 한다. Static이면 조상을 모두 Static으로 하고 물리 시뮬레이션을 끈다. Static이 될 수 없는 조상(`SceneComponent::CanHaveStaticMobility` — 스켈레탈 메시)을 만나면 그 바로 아래에서 월드 자리를 지켜 뗀다. 모두 기록 하나다.
   - UE와 다른 점: 스태틱 메시가 아닌 Movable 조상도 Stationary로 바꾼다(UE는 세기만 하고 바꾸지 않는다). 스태틱 메시 때문에 달라진 값은 그 위아래에 이어서 맞춘다. Static이 될 수 없는 조상은 바로 위가 아니어도 본다.
   - 함께 바꾼 수와 뗀 컴포넌트는 `CommandResult::sideEffects`로 알린다. 기본값 되돌리기(`ResetToDefault`)는 그 필드만 쓴다. Inspector의 Mobility 행에는 UE처럼 되돌리기가 없다.
7. **편집 표시**: 편집할 필드에 편집 메타데이터(UI 툴킷 CU1·7.3절의 `Edit`·`Category` 등)를 단다. CU1 어휘가 생기기 전에는 setter만 먼저 단다.

### 3.2 대상 필드

| 클래스 | 필드 | 편집 경로 | 비고 |
|---|---|---|---|
| SceneComponent | `relativeTransform` | setter | `Apply` = 변환 전파(3.1절 3항). 멤버 경로(이동만 바꾸기)도 최상위 setter를 지난다, 무효 값은 받고 경고(3.1절 4항, WE3 시험) |
| SceneComponent | `absoluteLocation`·`absoluteRotation`·`absoluteScale` | setter | `Apply` = 월드 변환 다시 계산 + 전파 |
| SceneComponent | `visible`·`hiddenInGame` | setter | `Apply` = Render 상태 dirty |
| SceneComponent | `mobility` | setter, `SetProperty`가 부모와 자식도 맞춤 | 3.1절 6항 |
| SceneComponent | `attachParent`·`attachSocket` | 구조 명령 | 3.1절 6항 |
| Actor | `enabled` | setter | `Apply` = 활성 전환을 사후 대기열에(3.1절 3항) |
| Actor | `tags` | setter | |
| Actor·Component | `tickSettings` | setter | 지금 쓰기 가능 필드 — setter로 바꿔 한 길로. Tick은 시작 때 한 번 등록되므로(`Component.h:30`) `Apply`가 다시 등록한다 |
| Actor | `components`·`rootComponent` | 구조 명령 | Registry 참조 |
| Actor | `entityGuid` | 없음 | 2.1절 |
| Component | `enabled`·`componentTags` | setter | `enabled`는 Actor와 같다 |
| `BoxComponent`, `SphereComponent`, `CapsuleComponent` | `boxExtent`, `sphereRadius`, `capsuleRadius`, `capsuleHalfHeight` | setter | `Apply` = 모양 크기 효과(`Geometry`). 캡슐은 고친 필드만 자른다(24.3.6절) |
| `PrimitiveComponent` | `customPrimitiveData` | setter | `Apply` = 실행 중 값을 버리고 Render 효과([엔진 런타임](EngineRuntime/24-ComponentData/24.3-Primitives.ko.md) 24.3.11절) |
| Level | `name` | setter | 표시용 |
| Level | `actors` | 구조 명령 | Registry 참조 |
| 파생 컴포넌트(광원·메시·물리 등) | 각자의 편집 필드 | setter | WE3 뒤 컴포넌트 카탈로그 순서대로. 이 표의 공통 필드가 먼저다 |

## 4. 레벨 패키지의 World 몫(SP-AS2 = WE4)

[레벨 패키지](LevelPackage/README.ko.md) 문서가 정본이다(에셋 몫 1–5장 rocks-73, World 몫 6장). 이 장은 막힌 이유와 답의 대응만 둔다.

- **지금 막힌 이유와 답**(레벨 패키지 1.2절): (a) 에셋 Registry의 WorldOnly 거부는 그대로 두고 Level·Actor·Component는 대표 에셋 `LevelAsset`의 본문(graph v2 값)으로 담아 World registry로 바로 읽는다(LP-D1). (b) Level 객체는 export가 아니다 — 본문 노드는 Level에서 graph Include 발견이 정한다(레벨 패키지 6.2절). (c) native 파생은 리플렉션 조상 배치로 저장한다(LP-D7). (d) 형식은 레벨 패키지 2장, 생성 키는 World가 발급하는 생성 허가다(레벨 패키지 6.7절, LP-D6).
- **World가 정한 것**(레벨 패키지 6장): Actor·Level은 Outer·객체 이름이 없다(LP-W1 — Prefab D14 (가) 유지. 이 장의 옛 "Level 아래 Outer와 `<타입>_<n>` 이름" 요구는 export 수집 때문이었고 LP-D1로 사라졌다), 표시 이름 `label`은 EditorOnly 필드(LP-W2), 본문 노드·Level 소속과 쿠킹 제외(Strip), 저장 안전 지점, 레벨 저장 검증, 편입 옵션(레벨 AssetId)·편집 World 모드(Prefab D18 (가))·lease 자리·GC 클러스터, 생성 허가·Actor 묶음 편입, 레벨 복제의 다시 매기기(WE-D17 — `ReissueEntityGuids`와 같은 함수, 새 값 함수만 결정적).
- **순서**: 레벨 패키지 5.2절 LP1 → LP1w → LP2w → LP2 → LP3w → LP3 …. LP3 뒤 Strata ST4e(World 문서)·ST9a(Outliner·Level 열기·저장)가 풀린다.

## 5. 결정

모두 권장안이다.

| ID | 결정 | 버린 대안 |
|---|---|---|
| WE-D1 | Actor에 `entityGuid` 필드 | Entity 클래스를 새로 둔다 — Actor가 이미 Entity 역할이다 |
| WE-D2 | `entityGuid`는 실행 중에도 있는 일반 필드 | UE처럼 에디터 전용 + 쿠킹 때 따로 싣기 — 같은 값을 두 길로 다루게 된다 |
| WE-D3 | 값 없는 옛 데이터·편입 중복은 거부(원인 로그) | 경로 기반 결정적 값으로 보충, 중복은 새로 발급 — 조용한 대체는 하지 않는다 |
| WE-D4 | 복제 표지를 달지 않고, 편집 복제는 복제 뒤 `ReissueEntityGuids`, 레벨 에셋 복제는 쓰기 시점 결정적 변환(WE-D17), Tryout 복제는 유지 | `NonTryoutDuplicateTransient` — 에셋 Duplicate가 0을 써서 편입이 거부된다 |
| WE-D5 | World마다 Entity ID 색인 | 매번 Actor 목록을 훑기 — 편집 명령마다 O(n) |
| WE-D6 | Component는 Guid 없이 (Actor Entity ID, 객체 경로), 복원은 이름 지정 생성 | Component마다 Guid — 이름이 불변이라 필요 없고, UE와도 같다 |
| WE-D7 | setter `Apply`가 부수 효과를 갖고, 실행 중 API는 검사 뒤 생성 setter를 부른다 | 편집 경로 전용 부수 효과 — 두 길이 어긋나고 실행 중 변경이 통지되지 않는다 |
| WE-D8 | 값 검사는 그 형식의 모든 필드에서 거부해도 되는 값만 값 형식 `Validate`로(Transform은 두지 않는다 — 편집 경로는 받고 경고, UE와 같다), 상태 검사는 `BeforeEdit`, 실행 중 검사는 실행 중 API | `BeforeEdit`로 값 검사 — 새 값이 hook에 오지 않는다. Transform `Validate` — decode에서도 돌아 무효 transform을 경고로 받는 저장 데이터가 로드되지 않는다 |
| WE-D9 | 부착 관계는 setter가 아니라 구조 명령. `mobility`는 값 명령이 부모와 자식도 함께 씀(개정 14) | setter — 순환 검사·transform 보존이 setter 계약에 맞지 않는다 |
| WE-D10 | `EntityRef`(편집·기록용 값)와 `SoftEntityId`(리플렉션 값 형식)는 같은 값, 형식만 나눈다 | 하나로 — 편집 명령에 리플렉션 형식이 들어가 무거워진다 |
| WE-D11 | 쿠커가 만드는 Actor는 원본 Entity ID와 생성기 키로 결정적 값 | 무작위·생성 순번 — 쿠킹 결과가 매번·순서마다 달라진다 |
| WE-D12 | Level의 영속 식별은 레벨 패키지 AssetId | Level에도 Guid — 패키지 정체성과 둘이 된다 |
| WE-D13 | 프리팹 원형 인코딩·override 비교에서 `entityGuid`를 뺀다 | 넣는다 — 인스턴스마다 override, 저장마다 byte 변화 |
| WE-D14 | `DeriveGuid`는 Core 내부 콘텐츠 해시(BLAKE3) 위에 | SHA-256(프리팹 3.4절 초안) — 내부 해시 방향과 다르다 |
| WE-D15 | 레벨 인스턴스의 Entity ID = `DeriveGuid(levelInstanceGuid, entityGuid)` | 인스턴스마다 저장 값 재발급 — 같은 레벨 패키지를 공유할 수 없다 |
| WE-D16 | setter를 단 World 필드는 통지 필드 | 통지하지 않는다 — Inspector·바인딩이 실행 중 변경을 놓친다 |
| WE-D17 | 레벨 에셋 복제는 쓰기 시점 결정적 변환, 메모리 그래프 복제는 `ReissueEntityGuids`(무작위 + 대응표) | 모두 그래프를 고치는 방식 — 에셋 Duplicate는 원본 그래프를 고치지 않고 새 파일만 쓴다 |
| WE-D18 | `DeriveGuid`의 알고리즘·형식·도메인 변경은 새 `.vN` 도메인(형식 판 변경) | 제자리에서 바꾼다 — 세이브게임·네트워크의 모든 파생 ID가 조용히 바뀐다 |
| WE-D19 | 저장 참조는 필드 주인의 Level 기준 — 같은 Level이면 원래 값, 다른 Level이면 Entity ID. 풀기는 그 Level 원래 값 색인 → World 색인 | 늘 Entity ID — 레벨 인스턴스에서 패키지 안 참조가 풀리지 않는다 |

## 6. 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| WE1a | Core `DeriveGuid`(ContentHashing). `entityGuid` 필드·안정 ID 등록, Spawn 발급·`SpawnParams::entityGuid`·발급 실패, World 색인(Entity ID — 레벨 인스턴스 결합 포함)·`FindActorByEntityId`·`GetEntityId`, 편입 유일성 검사·값 없음 거부·`AdoptLevel(levelInstanceGuid)`, 색인 제거(파괴 요청·편입 실패 되감기·World API 밖 정리) | `DeriveGuid` 기준값·경계 시험, World 시험: 발급·이어받기·중복 `AlreadyExists`·파괴 요청 직후 같은 값으로 다시 Spawn·옛 Actor 정리가 새 항목을 지우지 않음·인스턴스 없이 다시 편입하면 거부·인스턴스 둘로 같은 Level 편입·값 없음 `CorruptData`·Level 안 겹침 거부·graph 왕복 값 유지. 기존 편입 시험은 원본이 살아 있는 World에 다시 편입하므로 인스턴스 편입으로 바꿨다 |
| WE1b | `ReissueEntityGuids`(메모리 그래프 — 복제 기능과 함께), `World::RestoreComponent`는 Strata ST4c2c로 옮김(17.7절), Spawn 발급 비용 측정 | 쓰는 곳과 함께 시험 |
| WE2 | `EntityRef`와 `Resolve`·`MakeEntityRef`(범위 규칙), Level 레코드의 인스턴스 Guid, `SoftEntityId` 리플렉션 값 형식(`ids add --type`, 직렬화·경로·값 같음) — `ReissueEntityGuids`의 참조 고치기는 WE1b와 함께 | 시험: Actor·Component·하위 객체 왕복, 상주하지 않으면 빈 handle, World 밖 객체 거부, 저장 왕복, 같은 레벨을 인스턴스 둘로 편입했을 때 패키지 안 참조가 각 인스턴스 안으로 풀림, 다른 Level에서 인스턴스 안 Actor 참조, 서로 가리키는 두 Actor를 복제한 뒤 새 쌍끼리 풀림 |
| WE3a | `relativeTransform` setter(`AssignRelativeTransform` — ReadOnly 유지, Notify, `Apply = OnRelativeTransformAssigned`), 실행 중 `SetRelativeTransform`이 검사 뒤 setter를 부르고 전파를 바로 끝냄, `Apply`는 전파 대기만 표시하고 World 대기열에 넣음 → `World::FlushDeferredEditEffects`(편집 기반이 편집·undo 뒤 부르고 Tick 시작에서도 돈다), 무효 값은 `Apply`가 경고(편집 경로는 받는다 — WE-D8), `SceneComponent::BeforeEdit`(Tryout·게임 World에서 시작한 Static·Stationary의 변환 편집 거부) | 시험: 멤버 경로(`relativeTransform.translation.x`) `EditField`가 setter를 지나 전파가 미뤄졌다가 flush 뒤 월드 Transform 반영, 비유한 값은 실행 중 API가 거부·편집 경로는 받고 경고 1건, `ApplyUndo`가 되돌리고 전파를 미룸, 게임 World Static 편집 거부 |
| WE3b | 3.2절 나머지 공통 필드(절대 플래그·가시성·`enabled`·`tags`·`tickSettings`·Level `name`)의 setter·`Apply`·통지, 실행 중 API가 setter를 부르게, 활성 전환·overlap 같은 사용자 콜백을 사후 대기열로, `tickSettings` 다시 등록 | 시험: 필드마다 편집·undo·실행 중 API가 같은 결과, 사용자 콜백이 묶음 밖에서 돈다, Registry 참조 필드 쓰기 거부 |
| WE4 | 레벨 패키지(4장) — [레벨 패키지](LevelPackage/README.ko.md) LP1w·LP2w·LP3w·LP7w | 그 문서 6.13절 |

WE1a가 먼저다(레벨 패키지와 Strata 구조 명령이 기다린다). WE1b는 쓰는 곳(복제 기능·구조 undo)과 같이 한다. WE3은 편집의 핵심인 변환(WE3a)을 먼저 하고 나머지 필드(WE3b)를 잇는다. WE2·WE3은 WE1 뒤 차례로 한다.

## 7. 다른 문서 개정

| 문서 | 고칠 것 | 시점 |
|---|---|---|
| [엔진 런타임](EngineRuntime/README.ko.md) 4.6절 Actor 필드 표, 14장 한계 | `entityGuid` 행, "Tick 설정 NATIVE" 표기(코드는 쓰기 가능 리플렉션 필드), World 필드 경로 편집 한계 해소(WE3), 레벨 저장 검증 (b) 셀 사이 참조(WE2) | 각 단계와 함께 |
| [프리팹](Prefab/README.ko.md) 3.4절, 4장 Unpack, 5장 World 단계 표·D12 | `DeriveGuid` 해시(WE-D14), Component 노드 파생 ID와 World 색인의 관계(2.4절), 원형 인코딩에서 `entityGuid` 제외(WE-D13), Actor 영속 Entity Guid = WE1, D12의 `SoftEntityId` = WE2 | WE1·WE2 |
| [변경 통지](ChangeNotification.ko.md) CN5, CN-D14 | World 필드 setter의 담당·기준 = 이 문서 3장, CN-D14의 "setter가 거부하는 값(Static Mobility)" 문장을 CN-D13(setter는 거부하지 않는다)과 맞게 — 거부는 `Validate`(형식 전체 불변식만)·`BeforeEdit`·실행 중 API | WE3 |
| [전체 계획](EngineImplementationPlan.ko.md) 22.1절 | `SetProperty`의 `actorGuid`·`componentGuid`를 `EntityRef`로 | WE2 |
| [레벨 스크립트](LevelScript/README.ko.md) LD6 | 셀 사이 참조 거부를 `SoftEntityId`로 풀기 | WE2 |
| [Rocks Strata](RocksStrata/08-Prerequisites.ko.md) 8.5절 | SP-WD1 = WE1·WE2, SP-WD2 = WE3, SP-AS2 = WE4 | 지금 |

## 8. 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 11 | 2026-12-26 | 실행 중 API가 쥔 표시를 대기 비트와 나눔(3.1절 3항). 같은 비트를 쓰던 때에는 실행 중 API의 통지 안에서 한 다른 필드 편집의 효과가 사라졌다(AnimationComposition 세션의 지적) |
| 1 | 2026-12-02 | 첫 초안. 조사 둘(Rocks World 식별·저장·필드 편집 현황, UE 5.8 액터 식별·레벨 저장·변환 편집) 바탕 |
| 14 | 2027-01-03 | `mobility`를 값 명령으로 고침: `SetProperty`가 부모와 자식을 UE 규칙으로 함께 맞춤(3.1절 6항) |
| 13 | 2026-12-24 | 미룬 편집 효과에 `Navigation`을 더함(3.1절 3항) — `PrimitiveComponent`와 `NavModifierVolume`의 내비 필드를 편집하거나 undo해도 navmesh가 따라간다([내비게이션](Navigation/11-Heightfields.ko.md) 11.3절) |
| 12 | 2026-12-26 | `customPrimitiveData`의 setter와 미룬 효과 `Render`(3.1절 3항, 3.2절). 비트 형식을 `uint16`으로 넓혔다 |
| 10 | 2026-12-24 | 모양 크기 필드의 setter와 미룬 효과 `Geometry`(3.1절 3항, 3.2절). 그전에는 setter 없는 ReadOnly라 Inspector에서 상자, 구, 캡슐의 크기를 바꿀 수 없었다 |
| 9 | 2026-12-11 | WE-D8 경고 시점: `relativeTransform` 무효 값 경고를 대입(`OnRelativeTransformAssigned`)이 아니라 미룬 Transform 효과 적용(`ApplyEditEffects`)에서 한 번 낸다 — 멤버 경로를 잇달아 쓰는 편집(Strata 29장 ST6d2b quaternion 네 멤버)의 중간 값이 경고되지 않게, 전파는 이미 그 시점이다 |
| 8 | 2026-12-07 | 1장 Component 이름 번호를 Actor·타입별 다음 번호로 맞춤(Prefab 10.7절 개정 7 — 가장 작은 빈 번호 찾기가 Actor당 O(n²)이었다) |
| 7 | 2026-12-07 | Strata 17장(ST4c2)에 맞춤: `RestoreComponent` 서명을 스냅샷·hold·위치로, 이름 놓기는 hold 오버로드 파괴의 정리 끝(2.4절·WE1b) |
| 6 | 2026-12-04 | 레벨 패키지 문서 확정에 맞춤(그 문서 5.4절 요청): 4장을 레벨 패키지 문서 요약으로, 레벨 에셋 복제는 복제 hook + `RemapEntities`(WE-D17), 대상 레벨 힌트는 `entityLevels`(LP-D9), `SoftObjectRef` 거부 자리는 MetaCompiler·저장·쿠커(LP-D8), Actor Outer·이름 없음(LP-W1)·`label` EditorOnly(LP-W2) |
| 5 | 2026-12-02 | WE3b 구현과 리뷰(필수 2·권장 4·참고 4) 반영: 미룬 편집 효과를 객체별 비트(`EditEffect`)로 일반화, 실행 중 API는 비트를 먼저 켜고(대기열 안 씀) 쓰였을 때만 끈다, Tick은 제자리 갱신(`TickScheduler::RegistrationOf`), 파괴 요청 객체 편집 거부, 태그 편집 경로 한계 |
| 4 | 2026-12-02 | WE3a 구현 중 정정: WE-D8의 Transform `Validate`를 철회(형식 hook은 decode에서도 돌아 무효 convex transform을 경고로 받는 쿠킹 데이터가 로드되지 않았다). `relativeTransform` 편집 경로는 무효 값을 받고 경고(UE 5.8 `SetRelativeLocationAndRotation`과 같다), 실행 중 API는 거부 |
| 3 | 2026-12-02 | 에셋 세션(rocks-73) 리뷰(필수 3·권장 4·참고 2) 반영: 레벨 에셋 복제는 쓰기 시점 결정적 변환(WE-D17 — 에셋 Duplicate는 메모리 그래프를 만들지 않는다), 다시 매기기 집합 안의 Entity 참조도 함께 고침, 레벨 인스턴스와 저장 참조의 범위 규칙과 Level 원래 값 색인(WE-D19), `SoftEntityId`는 패키지 의존을 만들지 않음(힌트는 레벨 패키지 스펙), World 객체 대상 `SoftObjectRef` 저장 거부, `DeriveGuid` 변경은 새 도메인(WE-D18), Actor export 이름은 `<타입>_<n>`·정체성 아님, 쿠커 키 규칙과 처리기 버전 |
| 2 | 2026-12-02 | 교차 검증(리뷰어 1명, 필수 6·권장 9·참고 5) 반영: 값 검사를 `Validate`로(`BeforeEdit`에는 새 값이 없다), 복제 표지 대신 `ReissueEntityGuids`(에셋 Duplicate가 0을 쓴다), 레벨 인스턴스 Entity ID 결합(WE-D15), 이름 지정 복원 생성 `RestoreComponent`와 색인 제거를 파괴 요청 때로, 프리팹 원형 인코딩에서 `entityGuid` 제외(WE-D13), `mobility`를 구조 명령으로, `tickSettings` 쓰기 가능 사실 정정과 다시 등록, undo는 `Apply`만 부른다는 정정, 통지 필드와 실행 중 API가 setter를 부르는 한 길(WE-D16), `Apply` 안 사용자 콜백을 사후 대기열로, 발급 실패·비용·네트워크 수신, 쿠커 값의 키, `DeriveGuid` 해시 BLAKE3(WE-D14), Actor Outer·이름·`label` 요구, 다른 문서 개정 보강, 시험 보강 |
