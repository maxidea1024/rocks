# 엔진 런타임 — 47. 자식 Actor 컴포넌트(CM5)

[목차](README.ko.md)

## 47. 자식 Actor 컴포넌트(CM5)

설계일 2027-01-02, 초안. 교차 검증 전이고 코드는 없다. 47.3절의 템플릿, 47.4절의 등록 중 스폰, 47.7절의 주소는 Prefab 담당의 의견(2027-01-02)을 반영했다.

[컴포넌트 카탈로그](../ComponentCatalog/03-RequiredComponents.ko.md) CM5의 `ChildActorComponent`다(UE `UChildActorComponent`). Actor 안에 다른 클래스의 Actor를 하나 넣는다. 전차 위의 포탑, 문 옆의 단말기처럼 제 수명과 Tick을 가진 부품이 대표 쓰임이다.

UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8), `CAC.cpp` = `E/Private/Components/ChildActorComponent.cpp`, `A.cpp` = `E/Private/Actor.cpp`.

### 47.1 범위

- 들어가는 것: 컴포넌트와 자식의 수명, 부모를 묻는 Actor 함수, 시작 순서, 편집기에서 고르기와 목록, 복제, 저장 게임.
- 프리팹을 자식으로 고르는 것은 넣지 않는다. 블루프린트를 자식으로 두는 UE의 쓰임은 프리팹 중첩([Prefab 15장](../Prefab/12-Pf6NestingVariant.ko.md))이 맡는다. 이 컴포넌트는 C++와 Sparks의 Actor 클래스만 받는다. World는 Prefab에 의존할 수 없다.
- 프리팹 중첩은 본문에 정해진 부분이라, 실행 중에 자식을 다른 프리팹으로 바꾸는 일은 대신하지 못한다. 그때는 게임 코드가 `SpawnPrefab`에 부착 부모를 준다.
- UE의 실험 기능인 인스턴스별 자식 속성(`ExperimentalAllowPerInstanceChildActorProperties`)은 넣지 않는다. UE에서도 기본으로 꺼져 있다.

### 47.2 데이터

`World` 모듈의 `World/ChildActorComponent.h`에 둔다. Actor가 자기 부모를 답해야 하므로 World보다 위에 둘 수 없다. `SceneComponent`의 파생이다.

| 필드 | 기본값 | UE |
|---|---|---|
| `childActorClass`(`ClassRef<Actor>`) | 없음 | `ChildActorClass` |
| `setsChildOwner`(bool) | false | `bSetOwner` — 자식의 owner를 이 컴포넌트의 Actor로 둔다 |
| 템플릿 값 | 없음 | `ChildActorTemplate` — 47.3절 |

- 자식을 가리키는 값은 저장하지 않는 `WeakObjectRef<Actor>`다. 자식을 살려 두는 강한 간선은 Level의 `spawnedActors`가 쥔다.
- UE `bChildActorIsTransient`는 두지 않는다. Rocks의 자식은 늘 저장하지 않는다(47.4절).

### 47.3 템플릿

UE는 클래스 원형의 컴포넌트마다 템플릿 Actor를 하나 둔다. 자식은 클래스 기본값이 아니라 그 템플릿에서 만들어진다. 놓인 인스턴스는 템플릿을 따로 갖지 않고 원형의 것을 쓴다(`CAC.cpp` `Serialize`, `SetChildActorClass`).

**결정:** 템플릿은 클래스 기본값과 다른 필드만 담은 부분 Record의 묶음이다. 자식 Actor와 그 선언 subobject마다 하나씩이다. 쓰기는 `ObjectSerialization/PartialRecord.h`의 `ApplyPartialRecord`를 쓴다. 자식을 `SpawnActorDeferred`로 만든 뒤 `FinishSpawning` 전에 적용한다.

UE처럼 템플릿 Actor를 컴포넌트의 안쪽 객체로 저장하지 않는다. 편입과 레벨 소속 판정은 "Actor는 Outer가 없다"(LP-W1)를 전제한다(`LevelMembership.cpp`, `WorldLevelAdoption.cpp`, `WorldActorAdoption.cpp`). 안쪽 Actor는 장부와 Level 클러스터에 들지 않는데 그 컴포넌트는 바깥 Actor의 소속으로 클러스터에 들어가, 레벨이 내려갈 때까지 남을 수 있다.

지킬 것:

- 레벨 저장과 쿠킹은 Record의 바이트 안을 모른다. 안에 든 에셋 참조, 클래스 사용, 태그, Soft 값을 모으는 길을 둔다. 배치의 override는 `CollectLevelPlacement*`가 그 일을 한다. 빠뜨리면 쿠킹에서 의존 에셋이 조용히 빠진다.
- 클래스를 바꾸면 같은 필드의 값만 남긴다(UE `CopyPropertiesForUnrelatedObjects`).
- 이 몫은 CHA2로 나누고 구현 전에 따로 교차 검증을 받는다. CHA1은 클래스 기본값으로만 만든다.

### 47.4 만들고 없애기

**만드는 때.** 컴포넌트의 등록이 끝난 직후다. `OnRegister` 안에서는 만들지 않는다. World가 그 hook을 컴포넌트를 빌린 채, `registered_`가 서기 전에 부르기 때문이다(`WorldComponents.cpp` `RegisterComponentNow`). 또 `OnRegister`가 실패하면 World는 `OnUnregister`를 부르지 않아, 그 안에서 만든 자식이 남는다. World가 등록에 성공한 뒤 빌림을 놓고 자식을 만든다.

순서는 UE `CreateChildActor`를 따른다.

1. 클래스가 없으면 아무것도 하지 않는다. 자식이 있으면 먼저 없앤다.
2. 고리를 검사한다. 이 컴포넌트의 Actor부터 부모 Actor를 따라 올라가며 클래스가 `childActorClass`와 정확히 같은 것이 있으면 만들지 않고 Error 로그를 남긴다. UE와 같은 판정이고, 파생 클래스는 걸리지 않는다. 그래서 서로 다른 파생이 번갈아 나오는 고리를 위해 깊이 한도 `MaxChildActorDepth`를 둔다. 값은 16이다. 자식의 `FinishSpawning`이 부모의 등록 안에서 돌아 호출이 겹치므로 부착 깊이 한도(4096)처럼 크게 둘 수 없다.
3. `SpawnActorDeferred`로 만든다. Level은 부모 Actor의 Level이고 `transient`를 켠다. 자리가 막혀도 만든다(`SpawnCollisionMethod::AlwaysSpawn`).
4. 부모 컴포넌트를 적는다. `FinishSpawning`보다 먼저라 자식의 `OnAwake`가 부모를 물을 수 있다.
5. `onConfigure` 콜백이 있으면 부른다(UE `CustomizerFunc`).
6. `FinishSpawning`을 부른다. 루트가 없으면 `SceneComponent`를 하나 만들어 루트로 둔다.
7. 자식의 루트를 이 컴포넌트에 붙인다. 위치와 회전은 이 컴포넌트에 맞추고 자식 루트의 scale은 지킨다(UE `SnapToTargetNotIncludingScale`). 붙이는 동안만 루트의 Mobility를 컴포넌트의 것으로 보고 부착 규칙을 통과시킨 뒤 원래 값으로 되돌린다.
8. `childActorCreated` 이벤트를 부른다.

자식을 만들지 못한 것은 부모의 실패가 아니다. 등록 실패로 돌려주면 World가 이 컴포넌트를 Actor에서 없애기 때문이다. 자식을 정리하고 Warning을 남긴다. 부모는 자식 없이 산다. UE도 `SpawnActor`가 null이면 그대로 지나간다.

**없애는 때.** 컴포넌트가 등록에서 풀리거나 없어질 때, 클래스를 바꿀 때, `DestroyChildActor`를 부를 때다.

- World는 컴포넌트를 없앨 때 거기 붙은 다른 Actor를 살아남는 조상으로 옮겨 붙인다(`RehomeChildren`, ERD210). 자식 Actor가 거기 걸리면 곧 없어질 것을 한 번 옮기고 이동 통지까지 낸다. 그래서 자식의 파괴 요청은 `RehomeChildren`보다 먼저 하고, `RehomeChildren`은 이 컴포넌트가 만든 자식을 건너뛴다.
- 자식에 붙어 있던 남의 Actor는 없애지 않는다. 자식이 없어질 때 ERD210의 규칙대로 옮겨 붙는다. 자식을 다시 만드는 경우(클래스 바꾸기)에는 UE처럼 새 자식에 다시 붙인다. 붙은 Actor, socket 이름, 상대 Transform을 기억한다.
- 게임이 자식을 직접 없애면 컴포넌트의 참조만 비운다. 다시 만들지 않는다(UE `OnChildActorDestroyed`).
- Level이 내려가는 중이면 자식을 따로 없애지 않는다. Level의 정리가 함께 한다.

**저장하지 않는 자식.** UE의 자식은 레벨에 저장되고, 읽은 뒤 템플릿이 있으면 다시 만든다(`PostLoad`의 `bNeedsRecreate`). 저장한 값은 그때 버려진다. Rocks는 저장하지 않고 늘 다시 만든다. 보이는 결과가 같고, 자식 클래스의 기본값을 바꾸면 놓인 레벨도 따라온다.

### 47.5 시작과 활성

- 자식의 `OnStart`는 부모 Actor가 시작한 뒤에 온다. 부모가 기다리면 자식도 기다린다(UE `A.cpp` 4512행 부근). 자식은 부모의 `FinishSpawning`이 끝나기 전에 만들어지므로 시작 대기 목록에서 부모보다 앞에 선다. 그대로 두면 먼저 시작하거나, 기다리게만 하면 한 프레임 늦는다. 그래서 목록을 훑을 때 부모가 시작하지 않은 자식은 건너뛰고, 부모의 컴포넌트가 시작할 때 그 자식을 시작한다(UE `UChildActorComponent::BeginPlay`).
- 부모를 숨기거나 끄는 것은 자식에 옮기지 않는다. UE `SetActorHiddenInGame`도 자식 Actor의 값을 바꾸지 않는다.

### 47.6 Actor에 더하는 함수

| 함수 | UE |
|---|---|
| `IsChildActor()` | `IsChildActor` |
| `ParentComponent()` | `GetParentComponent` |
| `ParentActor()` | `GetParentActor` |
| `World::CollectChildActors(actor, includeDescendants, out)` | `GetAllChildActors` |

부모 컴포넌트는 저장하지 않는 `WeakObjectRef`다. 부모 컴포넌트가 죽으면 자식이 아닌 Actor가 된다.

이 함수가 생기면 함께 고칠 자리:

- Plume의 Actor 찾기 재귀(PUO38): `SkeletalMeshPortResolve.cpp`, `StaticMeshPortResolve.cpp`.
- 물리 constraint의 대상 찾기([36장](36-PhysicsHelpers.ko.md) 11항).
- WorldSettings의 자식 Actor 단계([03-Fields](../WorldSettings/03-Fields.ko.md)).
- 툴바와 Outliner의 잠시 숨기기([RocksStrata 44장](../RocksStrata/44-ToolBarOutlinerFinish.ko.md)): 자식은 부모의 잠시 숨김을 따른다.

### 47.7 저장 게임과 복제

- 자식에 새 영속 ID를 주지 않는다. `transient` Actor는 Entity ID를 이어받을 수 없다(17.3절 ERD236). 자식의 주소는 (부모의 World 안 Entity ID, 컴포넌트 경로)다. 컴포넌트 경로는 Actor 아래 이름을 `.`로 이은 것으로, Entity 연결의 `ActorAdoptLink::subPath`와 같은 모양이다.
- 부모의 `entityGuid`는 쓰지 않는다. 같은 레벨을 여러 번 편입하면 그 값이 겹친다.
- 자식의 자식은 부모도 `transient`다. 영속 ID가 있는 가장 가까운 Actor에서 시작해 경로를 잇는다.
- 저장 게임은 부모를 되살린 뒤 이 주소로 자식을 찾아 값을 쓴다. [SaveGame](../SaveGame.ko.md)이 이 주소를 받게 하는 일은 CHA4에서 맞춘다.
- UE는 복제하는 자식을 클라이언트에서 만들지 않는다. 서버가 만든 자식이 복제되어 오고, 컴포넌트가 그 참조를 받는다(`IsChildActorReplicated`). 자식 클래스가 복제하지 않으면 양쪽이 저마다 만든다. Rocks도 이 규칙을 따른다. CHA4 전까지 복제하는 클래스는 클라이언트에서 만들지 않는 것까지만 지킨다. 받은 자식에 부모 컴포넌트를 적는 시점은 [GameNetworking](../GameNetworking/README.ko.md)과 맞춘다.

### 47.8 편집기

- 편집 World에서도 자식을 만든다. 실행 hook은 없고 등록까지만 한다.
- 자식을 클릭하면 부모 Actor가 선택된다(UE `GetSelectionParent`). `Actor::PickTarget`이 부모를 돌려준다. 자식의 자식이면 가장 바깥 부모까지 올라간다.
- 자식은 따로 지우거나 복제할 수 없다. Outliner에는 나오지 않는다. UE는 자식을 부모 아래에 보이는 설정이 있다(`EditorTreeViewVisualizationMode`). 이것은 뒤로 미룬다.
- 클래스나 템플릿을 고치면 자식을 다시 만든다. undo도 같다. 자식 자체는 undo 기록에 들어가지 않는다.
- 클래스 고르기에서 놓을 수 없는 클래스와 이 컴포넌트를 가진 클래스 자신은 나오지 않는다(UE `OnlyPlaceable`, `IsDataValid`).

### 47.9 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| CHA1 | 컴포넌트, 만들고 없애기, Actor 함수, 시작 순서 | 등록과 해제, 부모 파괴, 직접 파괴, 고리와 깊이, 루트 없는 자식, scale, Static 부모, 구간의 뒤 Actor가 실패, 자식의 `OnAwake`가 부모를 파괴, 프리팹 전파로 부모를 새로 만듦, 할당 실패 |
| CHA2 | 템플릿 값 | 레벨과 프리팹 저장 왕복, 클래스 바꾸기, 쿠킹이 Record 안의 에셋을 담는지, Sparks reload |
| CHA3 | 편집기: 고르기, 목록, 지우기와 복제, undo | EditorTests와 실제 화면 |
| CHA4 | 자식의 주소, 저장 게임, 복제 | 저장과 되살리기, 서버와 클라이언트 |
| CHA5 | 부모를 묻는 기존 자리(47.6절) | 자리마다 하나 |

### 47.10 UE와 다른 점

| 항목 | UE | Rocks | 까닭 |
|---|---|---|---|
| 자식의 저장 | 레벨에 저장 | 저장하지 않고 다시 만듦 | UE도 템플릿이 있으면 읽은 뒤 다시 만든다 |
| 고리 검사 | 클래스만 | 클래스와 깊이 한도 | 서로 다른 파생의 고리도 끝나야 한다 |
| 템플릿 | 안쪽 Actor 객체 | 기본값과 다른 필드의 부분 Record | Rocks의 Actor는 Outer가 없다 |
| 자식의 이름 | 기억했다가 다시 씀 | 다루지 않음 | 식별은 47.7절의 주소가 맡는다 |
| 블루프린트 자식 | 됨 | 프리팹 중첩 | 같은 일을 하는 기능이 이미 있다 |
