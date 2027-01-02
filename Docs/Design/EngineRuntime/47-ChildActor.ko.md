# 엔진 런타임 — 47. 자식 Actor 컴포넌트(CM5)

[목차](README.ko.md)

## 47. 자식 Actor 컴포넌트(CM5)

설계일 2027-01-02, 개정 3(2027-01-02, 47.11절). CHA1은 코드까지 썼고 네이티브 빌드와 시험 실행은 아직이다. 47.3절의 템플릿, 47.4절의 등록 중 스폰, 47.7절의 주소는 Prefab 담당의 의견(2027-01-02)을 반영했다.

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

- 부모와 자식의 연결은 객체의 필드가 아니라 World의 장부에 둔다. 컴포넌트 레코드의 `childActor`와 자식 레코드의 `parentComponent`다. 객체를 빌리지 않고 읽을 수 있고, 저장이나 복제에 섞이지 않는다. 자식을 살려 두는 강한 간선은 Level의 `spawnedActors`가 쥔다.
- UE `bChildActorIsTransient`는 두지 않는다. Rocks의 자식은 늘 저장하지 않는다(47.4절).

### 47.3 템플릿

UE는 클래스 원형의 컴포넌트마다 템플릿 Actor를 하나 둔다. 자식은 클래스 기본값이 아니라 그 템플릿에서 만들어진다. 놓인 인스턴스는 템플릿을 따로 갖지 않고 원형의 것을 쓴다(`CAC.cpp` `Serialize`, `SetChildActorClass`).

**결정:** 템플릿은 클래스 기본값과 다른 필드만 담은 부분 Record의 묶음이다. 자식 Actor와 그 선언 subobject마다 하나씩이다. 쓰기는 `ObjectSerialization/PartialRecord.h`의 `ApplyPartialRecord`를 쓴다. 이 함수는 아직 공개하지 않은 객체에만 쓸 수 있고 `SpawnActorDeferred`는 안에서 공개까지 마친다. 그래서 스폰의 트랜잭션 안에서, 선언 subobject를 만든 뒤 `Commit` 앞에 적용한다. 저장 게임의 값(`ApplySavedActorValues`)보다 먼저 써서 저장 값이 이긴다.

UE처럼 템플릿 Actor를 컴포넌트의 안쪽 객체로 저장하지 않는다. 편입과 레벨 소속 판정은 "Actor는 Outer가 없다"(LP-W1)를 전제한다(`LevelMembership.cpp`, `WorldLevelAdoption.cpp`, `WorldActorAdoption.cpp`). 안쪽 Actor는 장부와 Level 클러스터에 들지 않는데 그 컴포넌트는 바깥 Actor의 소속으로 클러스터에 들어가, 레벨이 내려갈 때까지 남을 수 있다.

지킬 것:

- 레벨 저장과 쿠킹은 Record의 바이트 안을 모른다. 안에 든 에셋 참조, 클래스 사용, 태그, Soft 값을 모으는 길을 둔다. 배치의 override는 `CollectLevelPlacement*`가 그 일을 한다. 빠뜨리면 쿠킹에서 의존 에셋이 조용히 빠진다.
- 클래스를 바꾸면 같은 필드의 값만 남긴다(UE `CopyPropertiesForUnrelatedObjects`).
- 이 몫은 CHA2로 나누고 구현 전에 따로 교차 검증을 받는다. CHA1은 클래스 기본값으로만 만든다.

### 47.4 만들고 없애기

**만드는 때.** 컴포넌트의 등록이 끝난 직후, `RegisterComponentNow`의 끝이다. 부르는 곳이 둘(`AwakenActor`, `AdvanceComponent`)이라 한쪽에만 두면 실행 중에 더한 컴포넌트가 빠진다. `OnRegister` 안에서는 만들지 않는다. World가 그 hook을 컴포넌트를 빌린 채, `registered_`가 서기 전에 부르기 때문이다. 또 `OnRegister`가 실패하면 World는 `OnUnregister`를 부르지 않아, 그 안에서 만든 자식이 남는다.

순서:

1. 클래스가 없으면 아무것도 하지 않는다. 자식이 있으면 먼저 없앤다.
2. 고리를 검사한다. 이 컴포넌트의 Actor부터 부모 Actor를 따라 올라가며 클래스가 `childActorClass`와 정확히 같은 것이 있으면 만들지 않고 Error 로그를 남긴다. UE와 같은 판정이고, 파생 클래스는 걸리지 않는다. 그래서 서로 다른 파생이 번갈아 나오는 고리를 위해 깊이 한도 `MaxChildActorDepth`를 둔다. 값은 16이다. 자식의 `FinishSpawning`이 부모의 등록 안에서 돌아 호출이 겹치므로 부착 깊이 한도(4096)처럼 크게 둘 수 없다.
3. `SpawnActorDeferred`로 만든다. Level은 부모 Actor의 Level이고 `transient`를 켠다. 부모가 편집기의 미리보기 Actor면 자식도 `editorPreview`다. 자리가 막혀도 만든다(`SpawnCollisionMethod::AlwaysSpawn`). Transform은 이 컴포넌트의 월드 Transform이고 scale도 든다. 주지 않으면 자식의 물리 몸체와 `OnAwake`가 원점에서 돈다.
4. 부모 컴포넌트를 적는다. `FinishSpawning`보다 먼저라 자식의 `OnAwake`가 부모를 물을 수 있다. 다만 등록은 부모의 `OnAwake`보다 앞이므로 이때의 부모는 아직 깨지 않았다.
5. `onConfigure` 콜백이 있으면 부른다(UE `CustomizerFunc`).
6. `FinishSpawning`을 부른다. 루트가 없으면 `SceneComponent`를 하나 만들어 루트로 둔다.
7. 자식, 이 컴포넌트, 부모 Actor를 핸들로 다시 찾는다. 자식의 hook이 셋 중 무엇이든 없앨 수 있고, 그래도 `FinishSpawning`은 성공을 돌려준다. 하나라도 파괴 대기면 자식을 없애고 끝낸다.
8. 자식의 루트를 이 컴포넌트에 붙인다. 위치와 회전은 이 컴포넌트에 맞추고 월드 scale을 지킨다(UE `SnapToTargetNotIncludingScale`의 scale 규칙은 KeepWorld다). 3에서 준 scale이 남으므로 부모의 scale이 자식에 곱해진다. 부모 scale에 0이 있으면 월드 scale을 되돌릴 수 없으므로 클래스 루트의 상대 scale을 쓴다.
9. `childActorCreated` 이벤트를 부른다.

**붙이는 길.** UE는 붙이는 동안만 자식 루트의 Mobility를 컴포넌트의 것으로 바꾼다. Rocks에서는 이 방법을 쓸 수 없다. `AttachTo`가 초기화된 Actor의 Movable이 아닌 컴포넌트를 거부해서, Static 부모의 값으로 바꾸는 순간 막힌다. 그래서 Mobility를 바꾸지 않고 `SceneComponent::RestoreAttachment`로 잇는다. 레벨 편입과 재생성이 쓰는 경로이고, 움직일 수 있는지와 Static 자식의 부모를 검사하지 않는다.

자식을 만들지 못한 것은 부모의 실패가 아니다. 등록 실패로 돌려주면 World가 이 컴포넌트를 Actor에서 없애기 때문이다. 자식을 정리하고 Warning을 남긴다. 부모는 자식 없이 산다. UE도 `SpawnActor`가 null이면 그대로 지나간다.

**없애는 때.** 부모의 파괴를 **요청할 때** 자식도 같은 이유로 요청한다. 정리할 때가 아니다.

- `DestroyActorFor`는 자기를 큐에 넣기 전에 자식을 먼저 요청한다. 자식의 자식까지 내려간다. 컴포넌트 하나를 없앨 때(`MarkComponentDestroy`)는 그 컴포넌트의 자식을 요청한다.
- 정리할 때까지 미루면 부모가 없어진 프레임 동안 자식이 계속 Tick하고, 자식의 충돌체가 같은 프레임의 스폰을 막고, 자식의 종료 이유가 부모와 달라진다.
- 파괴 요청을 거치지 않고 등록이 풀리는 길(깨우기 실패, 시스템 상태 만들기 실패)에서도 등록을 푸는 자리가 자식을 요청한다.
- `RehomeChildren`에는 예외를 두지 않는다. 건너뛴 자식은 상대 값을 그대로 둔 채 부모에서 떨어져 월드 원점으로 튄다.
- 자식에 붙어 있던 남의 Actor는 없애지 않는다. ERD210의 규칙대로 옮겨 붙는다.
- 클래스를 바꿀 때는 새 자식을 만든 자리에서 곧바로 남의 Actor를 옛 자식에서 새 자식으로 옮긴다. socket 이름과 상대 Transform을 지킨다. UE는 붙은 Actor의 부모가 비었을 때만 옮기지만, Rocks의 옛 자식은 프레임 끝까지 남으므로 그 조건을 쓸 수 없다.
- 게임이 자식을 직접 없애면 컴포넌트의 참조만 비운다. 다시 만들지 않는다(UE `OnChildActorDestroyed`).

**저장하지 않는 자식.** UE의 자식은 레벨에 저장된다. 편집기에서는 읽은 뒤 템플릿이 있으면 저장한 것을 버리고 다시 만들고(`PostLoad`의 `bNeedsRecreate`), 쿠킹된 게임은 저장된 자식을 그대로 쓴다. Rocks는 저장하지 않고 늘 다시 만든다. 자식 클래스의 기본값을 바꾸면 놓인 레벨도 따라온다.

**저장 게임.** `savesWithWorld`를 켠 클래스가 자식이면 `SpawnedActorKeeper`가 자식을 따로 저장했다가 되살려 둘이 된다. 그래서 `World::SavesActor`가 자식에는 거짓을 돌려준다.

**재생성(Sparks reload).**

- 부착 기록(`CaptureActorRegeneration`)에서 컴포넌트가 만든 자식을 뺀다. 넣으면 옛 자식이 새 부모에 다시 붙고, 새 부모도 자식을 만든다.
- 부모와 자식이 함께 대상이면 자식은 끝내기만 하고 다시 만들지 않는다. 새 부모가 만든다. ScriptRuntime은 World를 모르므로 `ScriptRegenerationHandler::MakerOf`로 누가 만든 객체인지 묻는다. 이때 자식의 스크립트 값은 옮기지 않는다.
- 자식만 대상이면 재생성 자리(`RegenerationSlot`)가 부모 컴포넌트를 기억했다가 새 자식을 잇는다.

### 47.5 시작, 활성, 숨김

- 자식은 부모의 컴포넌트가 시작할 때 시작한다(UE `UChildActorComponent::BeginPlay`). 엔진은 컴포넌트의 `OnStart`를 Actor의 것보다 먼저 부르므로, 자식의 `OnStart`는 부모 컴포넌트의 시작 안에서, 부모 Actor의 `OnStart`보다 먼저 온다. UE도 같다.
- 시작 본문을 함수 하나(`StartActor`)로 뽑는다. 자식은 늘 시작 대기 목록에 남긴다. 목록을 훑는 중에 빼면 압축하던 자리가 어긋난다. 이미 시작한 것은 다음 훑기가 상태를 보고 뺀다.
- 목록은 부모가 시작하지 않은 자식을 건너뛴다. 이 검사는 꺼진 Actor의 시작을 관찰자에게 알리는 자리보다 앞이다. 뒤에 두면 꺼진 자식이 부모보다 먼저 네트워크에 알려진다.
- 컴포넌트의 시작은 켜져 있고 준비된 자식만 앞당긴다. 꺼진 컴포넌트의 자식, 아직 준비되지 않은 자식은 부모가 시작한 뒤 목록이 시작한다.
- 끄기(`SetEnabled`)는 자식에 옮기지 않는다.
- 부모가 보이지 않으면 자식도 그리지 않는다. 자식 Actor의 숨김 값은 바꾸지 않는다. UE `USceneComponent::ShouldRender`가 부모 컴포넌트를 함께 보는 것과 같다. `SceneComponent::IsVisible`이 부모 컴포넌트의 답도 보고, 부모 쪽의 숨김이 바뀌면 자식에 효과를 다시 보낸다.

### 47.6 Actor에 더하는 함수

| 함수 | UE |
|---|---|
| `IsChildActor()` | `IsChildActor` |
| `ParentComponent()` | `GetParentComponent` |
| `ParentActor()` | `GetParentActor` |
| `World::CollectChildActors(actor, includeDescendants, out)` | `GetAllChildActors` |

Sparks에서는 `IsChildActor`, `ParentComponent`, `ParentActor`로 부른다. 부모 컴포넌트가 죽으면 자식이 아닌 Actor가 된다.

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
- UE는 복제하는 자식을 클라이언트에서 만들지 않는다. 서버가 만든 자식이 복제되어 오고, 컴포넌트가 그 참조를 받는다(`IsChildActorReplicated`). 자식 클래스가 복제하지 않으면 양쪽이 저마다 만든다. Rocks도 이 규칙을 따른다. CHA4 전까지 복제하는 클래스는 클라이언트에서 만들지 않는 것까지만 지킨다. 이때 `CreateChildActor`는 `Unsupported`를 돌려준다. 받은 자식에 부모 컴포넌트를 적는 시점은 [GameNetworking](../GameNetworking/README.ko.md)과 맞춘다.

### 47.8 편집기

- 편집 World에서도 자식을 만든다. 실행 hook은 없고 등록까지만 한다.
- CHA4의 주소가 나오기 전까지, 레벨에 저장하는 객체가 자식을 가리키면 저장을 막고 알린다. 강한 참조와 `attachParent`는 지금 검사가 이미 막는다. 약한 참조는 만들 때마다 바뀌는 ID로 저장되어 다시 열면 말없이 끊기므로 같은 진단에 넣는다.
- 편집기에서 자식에 다른 Actor를 붙이면 부모 컴포넌트에 붙인다.
- 자식을 클릭하면 부모 Actor가 선택된다(UE `GetSelectionParent`). `Actor::PickTarget`이 부모를 돌려준다. 자식의 자식이면 가장 바깥 부모까지 올라간다.
- 자식은 따로 지우거나 복제할 수 없다. Outliner에는 나오지 않는다. UE는 자식을 부모 아래에 보이는 설정이 있다(`EditorTreeViewVisualizationMode`). 이것은 뒤로 미룬다.
- 클래스나 템플릿을 고치면 자식을 다시 만든다. undo도 같다. 자식 자체는 undo 기록에 들어가지 않는다.
- 클래스 고르기에서 놓을 수 없는 클래스와 이 컴포넌트를 가진 클래스 자신은 나오지 않는다(UE `OnlyPlaceable`, `IsDataValid`).

### 47.9 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| CHA1 | 컴포넌트, 만들고 없애기, Actor 함수, 시작 순서 | 등록과 해제, 부모 파괴, 직접 파괴, 고리와 깊이, 루트 없는 자식, scale, Static 부모, 구간의 뒤 Actor가 실패, 자식의 `OnAwake`가 자신이나 부모를 파괴, 프리팹 전파로 부모를 새로 만듦, 재생성(부모만, 자식만, 함께), 부모 숨김, 꺼진 부모와 꺼진 자식과 꺼진 컴포넌트의 시작, 물리 몸체가 원점에서 겹침 통지를 내지 않음, 프리팹과 레벨의 저장에 자식이 없음, 저장 게임에 둘이 되지 않음, 할당 실패 |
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
| 파괴 요청 | 즉시 | 부모의 요청과 같은 때, 정리는 프레임 끝 | Rocks의 파괴는 미룬다 |
| 붙일 때의 Mobility | 잠시 바꿈 | 바꾸지 않고 World 전용 경로 | 초기화된 Static 컴포넌트는 붙일 수 없다 |

### 47.11 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2027-01-02 | 초안 |
| 2 | 2027-01-02 | 교차 검증과 Prefab 담당의 검토를 반영: 파괴를 요청할 때로 옮김, `RehomeChildren` 예외를 뺌, 붙이는 길, 스폰 Transform과 scale, 시작 규칙, 숨김, 재생성, 저장 진단, 템플릿을 공개 전에 적용 |
| 3 | 2027-01-02 | CHA1 구현에서 정한 것: 연결을 World 장부에 둠, `RestoreAttachment`로 붙임, `SavesActor`, `MakerOf`와 재생성 자리 |
