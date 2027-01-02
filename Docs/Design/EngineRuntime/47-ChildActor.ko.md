# 엔진 런타임 — 47. 자식 Actor 컴포넌트(CM5)

[목차](README.ko.md)

## 47. 자식 Actor 컴포넌트(CM5)

설계일 2027-01-02, 개정 5(2027-01-02, 47.11절). CHA1은 코드까지 썼고 네이티브 빌드와 시험 실행은 아직이다. 47.3절의 템플릿, 47.4절의 등록 중 스폰, 47.7절의 주소는 Prefab 담당의 의견(2027-01-02)을 반영했다.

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

**결정(개정 4, 5):** 템플릿은 클래스 기본값과 다른 최상위 필드만 담은 `PropertyBag`의 묶음이다. 필드마다 묶음 하나를 두고, 자식 Actor와 그 선언 subobject마다 모은다. 스폰의 트랜잭션 안에서, 선언 subobject를 만든 뒤 `Commit` 앞에 쓴다. 저장 게임의 값(`ApplySavedActorValues`)보다 먼저 써서 저장 값이 이긴다. 자세한 것은 47.12절이다.

UE처럼 템플릿 Actor를 컴포넌트의 안쪽 객체로 저장하지 않는다. 편입과 레벨 소속 판정은 "Actor는 Outer가 없다"(LP-W1)를 전제한다(`LevelMembership.cpp`, `WorldLevelAdoption.cpp`, `WorldActorAdoption.cpp`). 안쪽 Actor는 장부와 Level 클러스터에 들지 않는데 그 컴포넌트는 바깥 Actor의 소속으로 클러스터에 들어가, 레벨이 내려갈 때까지 남을 수 있다.

지킬 것:

- 레벨 저장과 쿠킹이 템플릿 안의 에셋 참조, 클래스 사용, 태그, 번역 문구를 빠뜨리지 않아야 한다. 빠뜨리면 쿠킹에서 의존 에셋이 조용히 빠진다.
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

- **개정 6에서 바뀜: 자식의 ID를 부모 ID와 경로에서 유도한다(47.14절).** 아래 세 줄은 앞 설계다.
- 자식에 새 영속 ID를 주지 않는다. `transient` Actor는 Entity ID를 이어받을 수 없다(17.3절 ERD236). 자식의 주소는 (부모의 World 안 Entity ID, 컴포넌트 경로)다. 컴포넌트 경로는 Actor 아래 이름을 `.`로 이은 것으로, Entity 연결의 `ActorAdoptLink::subPath`와 같은 모양이다.
- 부모의 `entityGuid`는 쓰지 않는다. 같은 레벨을 여러 번 편입하면 그 값이 겹친다.
- 자식의 자식은 부모도 `transient`다. 영속 ID가 있는 가장 가까운 Actor에서 시작해 경로를 잇는다.
- 저장 게임은 부모를 되살린 뒤 이 주소로 자식을 찾아 값을 쓴다. [SaveGame](../SaveGame.ko.md)이 이 주소를 받게 하는 일은 CHA4에서 맞춘다.
- UE는 복제하는 자식을 클라이언트에서 만들지 않는다. 서버가 만든 자식이 복제되어 오고, 컴포넌트가 그 참조를 받는다(`IsChildActorReplicated`). 자식 클래스가 복제하지 않으면 양쪽이 저마다 만든다. Rocks도 이 규칙을 따른다. CHA4 전까지 복제하는 클래스는 클라이언트에서 만들지 않는 것까지만 지킨다. 이때 `CreateChildActor`는 `Unsupported`를 돌려준다. 받은 자식에 부모 컴포넌트를 적는 시점은 [GameNetworking](../GameNetworking/README.ko.md)과 맞춘다.

### 47.8 편집기

- 편집 World에서도 자식을 만든다. 실행 hook은 없고 등록까지만 한다.
- CHA4의 주소가 나오기 전까지, 레벨에 저장하는 객체가 자식을 가리키면 저장을 막고 알린다. 강한 참조와 `attachParent`는 지금 검사가 이미 막는다. 약한 참조는 만들 때마다 바뀌는 ID로 저장되어 다시 열면 말없이 끊기므로 같은 진단(`CrossLevelReference`)에 넣는다.
- 편집기에서 자식에 다른 Actor를 붙이면 가장 바깥 자식을 만든 부모 컴포넌트에 붙인다. 그 컴포넌트에는 자식의 socket이 없으므로 socket은 비운다.
- 자식을 클릭하면 부모 Actor가 선택된다(UE `GetSelectionParent`). `Actor::PickTarget`이 부모를 돌려준다. 자식의 자식이면 가장 바깥 부모까지 올라간다.
- 자식은 따로 지우거나 떼거나 복제할 수 없고, 자식에 컴포넌트나 하위 객체를 더하거나 지울 수도 없다. 기록 함수가 `Unsupported`로 거부하고 부모 컴포넌트를 고치라고 알린다. Outliner에는 나오지 않는다. UE는 자식을 부모 아래에 보이는 설정이 있다(`EditorTreeViewVisualizationMode`). 이것은 뒤로 미룬다.
- 클래스나 템플릿을 고치면 자식을 다시 만든다. undo도 같다. 자식 자체는 undo 기록에 들어가지 않는다.
- 컴포넌트를 지우면 붙어 있던 다른 Actor는 컴포넌트의 부모에 붙는다. 함께 없어질 자식은 대신 세울 후보가 아니다.
- 부모를 고르면 자식에도 선택 윤곽이 그려지고, 고른 것에 화면을 맞출 때 자식까지 담는다.
- 레벨의 스트리밍 행은 자식의 크기까지 덮는다(UE `ForEachStreamingRelevantComponent`). 자식은 자기 행이 없고 부모의 셀과 함께 생기고 없어진다.
- 레벨 메시 합치기는 자식을 모으지 않는다. 레벨을 열 때마다 다시 만들어져 합친 메시와 겹치기 때문이다.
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
| 템플릿 | 안쪽 Actor 객체 | 기본값과 다른 필드의 `PropertyBag` | Rocks의 Actor는 Outer가 없다 |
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
| 4 | 2027-01-02 | 템플릿의 저장을 부분 Record에서 `PropertyBag`으로 바꾸고 47.12절을 더함(교차 검증 전) |
| 5 | 2027-01-02 | 교차 검증과 Prefab 담당의 의견을 반영: 필드마다 묶음 하나, `LazyLoad` 묶음을 따로, 담지 않는 필드를 더 좁힘, 모르는 형식을 읽는 정책, Tick 설정, 루트 Transform, 쿠킹 태그, 한계 |
| 6 | 2027-01-02 | 47.14절(자식의 ID와 저장 게임)과 47.15절(복제)을 더함. 47.7절의 "새 영속 ID를 주지 않는다"를 바꿈. 47.14절은 반례 검토를 반영: 자식의 기록을 부모 ID와 클래스를 가진 목록으로 따로 둠 |

### 47.12 템플릿 상세(CHA2)

**왜 `PropertyBag`인가.** 부분 Record를 바이트 배열로 저장하면 리플렉션 인코더가 그 안을 보지 못한다. 배치의 override가 그렇게 저장하고, 그 값으로 Soft 값, 클래스 사용, Entity 값, 태그, 번역 문구 ID, 복제할 때의 참조 바꾸기에 저마다 hook을 두었다(`CollectLevelPlacement*`, `PrefabOverrideSoftValues.cpp`, `PrefabOverrideTextIds.cpp`). 자식 템플릿은 레벨 본문과 프리팹 본문 어느 쪽의 컴포넌트에도 있을 수 있어 그 hook을 두 벌 더 만들어야 한다. `PropertyBag`은 값의 형식을 함께 저장하는 리플렉션 값이라 인코더와 모으기가 다른 필드처럼 지나간다.

**데이터.**

| 타입 | 필드 |
|---|---|
| `ChildActorTemplatePart` | `subobject`(`Guid` — 선언 subobject의 `SubobjectGuid`, 0이면 Actor 자신), `values`(`Array<PropertyBag>`), `lazyValues`(`Array<PropertyBag>`, `LazyLoad`) |
| `ChildActorComponent` | `childActorTemplate_`(`Array<ChildActorTemplatePart>`) |

- 필드 하나에 묶음 하나다. 묶음 하나에 여러 필드를 담으면 필드 하나의 형식이 사라졌을 때 그 객체의 값을 모두 잃는다. 배치는 서술이 같으면 공유되므로 묶음이 많아도 배치 수는 필드 종류만큼이다.
- 묶음 속성의 `id`는 대상 클래스의 필드 ID, 이름은 필드 이름이다. 찾을 때는 늘 `id`를 쓴다.
- `LazyLoad` 필드(Sparks의 `Soft<…>` 필드도 그렇다)는 `lazyValues`에 담는다. 에셋 의존을 모을 때 바로 읽을 것과 나중에 읽을 것을 필드의 플래그로 가르는데, 한 필드에 섞으면 나중에 읽을 에셋까지 레벨과 함께 읽는다.
- 선언 subobject는 지금 Actor 바로 아래에만 있다. 사슬이 필요 없다.
- 단위는 최상위 필드다. struct의 멤버 하나만 달라도 그 struct를 통째로 담는다. 배치의 override는 멤버 단위라 여기가 더 거칠다. 클래스 기본값에서 같은 struct의 다른 멤버를 나중에 바꾸면 그 템플릿에는 전해지지 않는다.
- 부분은 Actor가 먼저이고 선언 subobject가 표의 순서로 뒤따른다. 묶음은 클래스 스키마의 필드 순서다. 같은 클래스의 같은 값이면 같은 바이트다.

**담지 않는 것.** 수집은 편집기 데이터가 있는 빌드에서만 된다. 아래 필드는 조용히 건너뛴다.

- `Transient`, 이벤트, 소유 목록, 선언 subobject를 가리키는 필드, 복제에서 빼는 필드(`DuplicateTransient`).
- 최상위 `EditorOnly` 필드(표시 이름, 폴더, 런타임 grid, 월드 레이어, HLOD 레이어, 컴포넌트 표시 이름). 편집기에서 물건을 정리하는 값이고 자식은 그 목록에 들지 않는다. struct 안의 `EditorOnly` 멤버는 struct와 함께 담고, 쿠킹된 실행에서는 쓸 때 건너뛴다.
- `ReadOnly`는 빼는 까닭이 되지 않는다. 경로로 쓰지 못한다는 뜻이고 저장은 하는 값이다(`mobility`, `actorEnableCollision`, 절차적 메시의 `sections`). 실행 상태는 `Transient`로 가른다.
- Actor의 정체성과 자리: Entity ID, owner, instigator, 루트의 부착 부모와 `attachSocket`.
- 루트의 상대 위치와 회전. 수집할 때 클래스 기본값의 것으로 바꾼 뒤 견준다(UE도 템플릿의 루트 위치를 지운다). scale은 담되 부착을 풀며 생긴 오차는 기본값과 같은 것으로 본다.

담을 수 없는 값은 건너뛰지 않고 알린다. 수집은 `Unsupported`와 함께 어느 필드인지 로그에 적는다.

- 객체 그래프의 한도(64 MiB)보다 큰 값은 `CapacityExceeded`다. 쓸 때는 배열을 원소마다 Record로 풀어 저장할 때보다 커지므로, 수집이 끝나기 전에 쓰는 모양으로 한 번 바꿔 확인한다.
- 자식의 자식에 준 템플릿. `PropertyBag`을 담은 struct라 아래 규칙에 걸린다.
- 대상 형식이 없는 `SoftObjectRef<>`. 묶음에 적을 대상 클래스가 없다.
- 객체 참조는 강한 것과 약한 것 모두 담지 않는다. 템플릿은 World 밖의 값이라 가리킬 객체가 없다.
- `InstancedStruct`, `PropertyBag`, `Optional`, 정적 배열, 그리고 그것을 담은 struct. 목록을 따로 적어 두지 않고, 그 필드의 서술을 만들어 배치를 등록해 보고 실패하면 담을 수 없는 것으로 본다.
- 지금 컴포넌트의 에셋 참조는 모두 `SoftObjectRef`라 담긴다. 걸리는 것은 `AiPerceptionComponent::sensesConfig` 같은 `InstancedStruct` 배열이다. 편집기는 이런 필드를 템플릿에서 읽기 전용으로 보인다.

기본값과 같은 필드는 담을 수 없는 형식이어도 오류가 아니다.

**읽기.** 묶음이 가리키는 struct나 enum이 없어지면 지금의 레벨과 프리팹 읽기는 본문 전체를 거부한다. 템플릿의 값 하나 때문에 레벨을 잃지 않도록, 레벨과 프리팹 본문을 읽을 때 형식을 모르는 묶음은 비우고 진단을 남긴다. 비운 값은 다음 저장에서 사라진다. 배치를 처음 보는 본문을 worker가 검증할 때는 Game 스레드가 배치를 등록하고 다시 검증한다([LevelPackage 3.3절](../LevelPackage/03-SaveLoad.ko.md)).

**쓰기.**

1. `SpawnParams`에 공개 전 콜백을 둔다. `ComponentCreateOptions::prepare`와 같은 모양이다: `prepare(ConstructionContext&, ObjectHandle stagedActor, Span<const ObjectHandle> subobjects, user)`. 자리는 `CreateDeclaredSubobjects`와 클러스터 가입 뒤, `ApplySavedActorValues` 앞이다. 실패하면 트랜잭션을 그 오류로 고정하고 Actor를 만들지 않는다. 콜백은 World를 바꾸지 않는다.
2. 부분마다 `SubobjectGuid`로 staged 객체를 찾는다. 없으면 그 부분을 건너뛰고 Warning을 남긴다.
3. 묶음을 Record로 인코딩하고, 그 필드의 값만 대상 타입의 ID와 버전을 단 새 Record에 옮겨 `ApplyPartialRecord`로 쓴다. 이 함수가 형식을 검사한다. 쿠킹된 실행에서는 `EditorOnly`를 건너뛰는 정책을 준다.
4. 대상 클래스에 없는 필드와 형식이 달라진 필드는 쓰기 전에 가려낸다. 나머지는 쓴다. 가려낸 필드는 Warning 하나에 모아 적는다.

`OnPostLoad`와 클래스 버전 마이그레이션은 돌지 않는다. 필드의 뜻을 버전으로 바꾼 클래스는 템플릿에 옛 뜻의 값이 남을 수 있다.

**Tick 설정.** Sparks 클래스의 `@tick`은 공개한 뒤 `tickSettings`에 쓰인다(`ApplyExternalTickDefaults`). 그대로 두면 템플릿의 `tickSettings`를 덮는다. 그래서 템플릿이 `tickSettings`를 준 객체에는 부르지 않는다. 수집도 클래스 기본값이 아니라 `@tick`을 적용한 값과 견준다.

월드 scale은 CHA1과 같이 지킨다. 템플릿이 준 루트 scale은 공개 전에 들어가므로 `MakeChildActor`가 읽는 클래스 루트의 상대 scale이 곧 템플릿의 값이다.

**복제하는 자식.** 클라이언트에서 만들지 않는 판정은 공개된 자식의 값을 본다(47.4절의 순서 3과 4 사이). 템플릿이 복제를 켜거나 꺼도 맞는다.

**값 넣기(C++와 Sparks).** 실행 중에는 `ChildActorConfigure` 콜백이나 만들어진 자식에 바로 쓰는 것으로 충분하다. 템플릿은 저장하는 값이라 편집기와 도구가 쓴다.

| 함수 | 하는 일 |
|---|---|
| `World::CaptureChildActorTemplate(source, out)` | 살아 있는 Actor와 그 클래스 기본값을 견주어 묶음을 만든다 |
| `ChildActorComponent::SetChildActorTemplate(parts)` | 템플릿을 바꾸고 자식을 다시 만든다. 지금 것과 같으면(`PropertyBagIdentical`) 아무것도 하지 않는다 |
| `ChildActorComponent::ChildActorTemplate()` | 읽는다 |

`childActorTemplate_`에도 클래스와 같은 setter를 둔다. 편집, undo, 프리팹 전파가 값을 쓰면 같은 `Rebuild` 효과로 자식을 다시 만든다. setter 안에서는 자식도 부모도 없애지 않는다.

**클래스 바꾸기.** 실행 중 API와 프리팹 전파는 클래스를 바꿔도 템플릿을 고치지 않는다. 새 클래스에 같은 필드 ID와 형식이 있는 값만 쓸 때 쓰이고, 나머지는 Warning 하나로 알린다. 원래 클래스로 되돌리면 값도 돌아온다. 편집 효과 안에서 템플릿을 고치면 undo 기록에 남지 않아, 클래스를 되돌려도 값이 사라진다. 그래서 쓰이지 않는 값을 지우는 일은 편집기가 클래스와 템플릿을 한 거래로 쓸 때 한다(CHA3). UE는 이름으로 맞추지만 Rocks의 필드 ID는 선언한 클래스에 딸리므로, 공통 기반에서 온 필드가 남는다.

**Sparks reload.** 클래스가 재생성되지 않아도 필드가 없어지거나 형식이 바뀔 수 있다. 저장된 값은 그대로 두고 쓸 때 가려낸다. 필드가 되돌아오면 값도 돌아온다. 값이 쓰는 struct나 enum 자체가 없어진 것은 여기에 들지 않는다. 그 묶음은 본문을 읽을 때 비워진다.

**시험.** 수집과 적용의 왕복(Actor, 선언 컴포넌트), 기본값과 같은 필드는 담지 않음, struct와 배열과 Soft 참조와 문구와 태그, 담지 못하는 필드의 오류, 사라진 필드와 형식이 바뀐 필드, 클래스 바꾸기, 저장 게임 값이 이김, 레벨과 프리팹 저장 왕복, 쿠킹이 템플릿에만 나오는 에셋을 담음, 프리팹 인스턴스가 템플릿을 override함, 프리팹에서 템플릿 값만 바꿔 저장하면 놓인 인스턴스의 자식이 새 값을 가짐(제자리 전파와 다시 펼치기), 그 값을 override한 인스턴스는 제 값을 지킴, 모르는 형식의 묶음만 비워지고 레벨은 열림, 템플릿의 `tickSettings`가 `@tick`을 이김, 나중에 읽을 에셋이 바로 읽을 의존에 들지 않음, 할당 실패마다 반쯤 쓴 자식이 없음.

**한계.**

- 프리팹 전파가 인스턴스를 다시 펼치면 부모 컴포넌트가 새로 생겨 자식도 새 handle이 된다. 밖에서 자식을 가리키던 참조와 선택, 열린 undo 기록은 새 자식으로 이어지지 않는다.
- 프리팹 인스턴스가 템플릿의 값 하나만 바꿔도 `childActorTemplate_` 배열 전체가 override다. 그 뒤 프리팹에서 바꾼 다른 템플릿 값은 그 인스턴스에 오지 않는다.
- 쿠킹할 때 노드에서 태그를 모으는 hook(스플라인 메시, 지형)은 자식의 컴포넌트를 보지 못한다. 자식은 레벨에 저장하지 않기 때문이다. CHA1에도 해당한다. 지형과 스플라인 메시를 선언 컴포넌트로 가진 클래스를 자식으로 쓰면 쿠킹이 만드는 데이터가 빠질 수 있으므로, 쿠킹은 그런 클래스를 만나면 Warning을 남긴다.

### 47.13 템플릿 편집과 자식의 값(CHA3)

UE는 `ChildActorTemplate`을 블루프린트 편집기에서만 보인다(`VisibleDefaultsOnly`, `ShowInnerProperties`). 레벨에 놓은 컴포넌트에서는 보이지 않고 고칠 수도 없다. Rocks도 같다.

**레벨.** Inspector는 클래스만 보인다. 자식의 값을 고치는 편집은 `CommandIssue::ChildActor`로 거부하고 알린다. 자식은 저장하지 않고 다시 만들므로, 받아 주면 고친 값이 다시 열 때 말없이 사라진다. 명령을 지나지 않는 `EditObjects`도 거부한다(`WorldDocument::FieldIssue`). 되돌리기와 Tryout 문서는 막지 않는다. 다른 것을 자식에 붙이는 편집은 부모 컴포넌트로 가므로(47.8절) 대상 자체는 거부하지 않는다.

**템플릿 편집 화면.** 프리팹 편집 화면이 생길 때 함께 만든다. 지금은 그 화면이 없다. 그때까지 템플릿은 코드가 `CaptureChildActorTemplate`과 `SetChildActorTemplate`으로 만든다. 그 설계에서 지킬 것은 다음과 같다(2027-01-02 검토).

1. 행의 대상은 그 화면의 World에 살아 있는 자식이다. 위 거부는 그 문서에서 템플릿이 담는 필드만 풀고, 나머지와 자식의 자식은 그대로 거부한다.
2. 자식 전체를 다시 모으지 않는다. 사용자가 고친 (객체, 필드)만 지금 템플릿에 합친다. 전체를 모으면 등록이나 construction이 바꾼 값까지 굳고, 담지 못하는 필드 하나 때문에 모든 편집이 실패한다.
3. 거래를 닫기 직전의 자식은 아직 옛 클래스다. `Rebuild`는 다음 flush에서 처리된다. 클래스를 바꾼 컴포넌트는 자식이 아니라 새 클래스의 스키마로 템플릿을 거른다.
4. 자식의 값 기록은 거래에서 뺀다. 없어진 자식에 undo가 쓰지 않게 한다. 기록부에 그 함수가 아직 없고, `Reverse`와 나눠 가진 단계는 고치지 않는다.
5. 템플릿이 지금 자식에서 나왔으면 `Rebuild`가 자식을 다시 만들지 않는다. 값을 견주지 말고, 쓸 때 자식의 handle을 적어 판정한다.
6. undo와 redo로 자식이 바뀌면 Inspector를 다시 짓게 알린다. 자식을 다시 만드는 일은 문서 revision을 올리지 않는다.
7. 프리팹 변형과 중첩에서는 물려받은 템플릿의 값이 기준이고, 없으면 클래스 기본값이다.

### 47.14 자식의 ID와 저장 게임(CHA4a)

#### ID

자식의 World 안 Entity ID는 `DeriveGuid("Rocks.World.ChildActorEntity.v1", 부모의 World 안 Entity ID, 컴포넌트 경로)`다. 47.7절은 주소를 (부모 ID, 경로)로 두었는데, 그 둘에서 ID를 구하면 찾기와 `SoftEntityId`가 있는 길을 그대로 쓴다.

- 부모 ID가 같으면 레벨을 다시 열어도, 저장 게임에서 되살려도 같은 값이다. 자식의 자식은 자식의 ID에서 다시 유도한다.
- 컴포넌트 경로는 Actor 아래 이름을 `.`로 이은 것이다.
- **유도하지 않는 자식**은 지금처럼 새 ID를 받고 저장하지 않는다. 그 자손도 같다.
  - 게임이 실행 중에 붙인 컴포넌트(`Runtime` 출처)의 자식. 자동 이름의 번호는 붙인 차례라, 불러온 뒤 다른 것을 먼저 붙이면 남의 값을 받는다. 컴포넌트 자신도 저장하지 않는다(SaveGame SV-D26).
  - 이름 없는 컴포넌트의 자식.
  - 그 ID를 다른 Actor가 쓰고 있을 때. Warning을 남긴다.
- 게임은 여전히 `transient`와 `entityGuid`를 함께 줄 수 없다. `MakeChildActor`만 비공개 길로 넘긴다.
- **자식을 바꿀 때.** 스크립트 안이면 옛 자식의 파괴가 아직 걸리지 않아 ID가 색인에 남아 있다. `DestroyActor`가 성공한 뒤, 새 자식을 만들기 전에 옛 자식을 색인에서 뺀다. 먼저 빼면 파괴가 거부될 때 살아 있는 자식을 찾지 못한다. 그 단계가 끝날 때까지 옛 자식의 `GetEntityId`도 같은 값을 주지만 `FindActorByEntityId`는 새 자식을 준다.
- ID는 개체가 아니라 **자리**를 가리킨다. 자식을 다시 만들면 옛 자식을 가리키던 `SoftEntityId`가 새 자식으로 이어진다.
- 난수 씨앗(`RandomSeedOf`)은 이 ID를 쓰지 않는다. 자식을 그 컴포넌트 아래의 객체로 보고, 컴포넌트가 지금까지 만든 횟수를 섞어 부모의 씨앗까지 올라간다. ID에서 구하면 게임이 만든 부모의 ID가 실행마다 달라 자식의 난수도 달라지고, 횟수가 없으면 다시 만든 자식이 같은 난수열을 받는다.
- 레벨 저장의 진단(47.4절)은 그대로 막는다. 레벨 파일의 참조는 그 레벨에 저장된 Actor만 가리킨다.

#### 기록

자식의 기록은 Actor의 기록(`actors`, `spawned`)과 섞지 않고 따로 둔다. 섞으면 클래스로 만든 Actor의 기록이 하나라는 규칙, 위치, `savesWithWorld`를 켜는 일이 자식에도 걸린다.

`SavedWorld::children`은 자식 ID마다 하나다.

| 항목 | 뜻 |
|---|---|
| `parent` | 부모의 Entity ID. 해시에서 부모를 되찾을 수 없어 따로 적는다 |
| `root` | 가장 바깥 부모의 Entity ID와, 그것이 레벨이 준 것인지 게임이 만든 것인지 |
| `type` | 자식의 클래스 ID |
| `objects` | 처음 값과 달라진 저장 필드(`SavedActor`의 것과 같다) |
| `state` | 이번 World에서 아직 쓰지 않음, 썼음, 게임이 그 자식을 없앰 가운데 하나. 저장하지 않는다 |

- 처음 값은 클래스 기본값에 템플릿을 쓴 값이다. 부모가 레벨의 것이든 게임이 만든 것이든 구할 수 있으므로 둘 다 달라진 것만 담는다.
- 위치와 부착은 담지 않는다. 자식의 루트는 부모 컴포넌트에 붙어 있다.
- `World::SavesActor`는 자식에 계속 거짓이다. 자식의 `savesWithWorld`도 보지 않는다.
- 파일에는 바깥 부모가 저장되는 것만 쓴다: 레벨이 준 Actor, 이번에 담은 게임 Actor, 내려가 있는 레벨의 게임 Actor. 게임이 만든 부모가 World에도 저장에도 없으면 담을 때와 레벨을 내릴 때 기록도 버린다. 되살리는 동안에는 만드는 중인 부모가 저장에서 빠져 있으므로 버리지 않는다. 가장 바깥 부모가 자식으로 적힌 파일은 받지 않는다. 기록이 고리를 이룰 수 있다.
- 형식은 목록 하나를 끝에 더하고 버전을 3으로 올린다. 2도 읽는다(자식 기록이 없다).

#### 되돌리기

자식은 부모의 컴포넌트를 등록할 때 생긴다. 부모의 값을 쓰는 때에는 아직 없다. 부모가 `OnAwake`나 그 뒤에 클래스를 정하면 더 늦다.

| 차례 | 하는 일 |
|---|---|
| 1. 공개 전, 템플릿 뒤 | `ApplySavedChildValues`. 기록이 있고, 아직 쓰지 않았고, **클래스가 같으면** 값을 쓴다 |
| 2. 부모에 이은 뒤, `configure`와 hook 앞 | `OnChildActorArriving`. 기록을 쓴 것으로 표시하고, 처음 값의 해시를 적고, 범위 보정을 알린다 |
| 3. 자식의 파괴를 요청할 때 | `OnChildActorEnded`. 처음 값을 잊고, 쓴 기록에 없앴다고 적는다. 그 기록은 다음에 담을 때 자손의 것까지 버린다. 아직 쓰지 않은 기록은 둔다 |

- **한 번만 쓴다.** 부순 포탑을 다시 세우면 템플릿의 값에서 시작한다. 1과 2를 나눈 것은 만들다 실패한 자식이 기록을 써 버리지 않게 하려는 것이다.
- **클래스가 다르면 쓰지도 버리지도 않는다.** 부모의 `OnAwake`가 클래스를 A에서 B로 바꾸면 A가 먼저 왔다 가고, B가 올 때 B의 값을 쓴다. 객체마다 견주는 것만으로는 부족하다. 이름과 타입이 같은 컴포넌트를 가진 다른 클래스에 값이 들어간다.
- 담을 때 살아 있는 자식이 있으면 그 기록이 앞의 것을 대신한다. 없으면 쓰지 않은 기록을 그대로 다시 담는다. 되살아나는 hook 안에서 담거나 레벨을 내려도 아직 만들지 않은 자식의 값이 빠지지 않는다.
- **부모의 기록을 쓴 때만 자손의 기록을 쓴다.** 부모가 다른 클래스로 왔으면 그 아래의 이름이 같은 자식도 남의 것이다. 그래서 달라진 값이 없는 자식도 자손이 있으면 기록을 둔다.
- **만들지 못해 되돌리는 자식은 기록을 다시 기다리게 한다.** 자식이나 그 위의 부모가 `OnAwake`에서 실패했거나, 같은 배치의 다른 Actor가 실패해 함께 되돌리거나(SaveGame SV-D28), 자식을 붙이지 못했거나, 만든 컴포넌트가 실패한 경우다. 되살리지 못한 부모는 다음에 레벨이 올라올 때 다시 만든다(SaveGame SV-D30).
- 기다리는 기록과 클래스가 다른 자식이 있고 그 자식이나 부모가 시작했으면(`Playing`) 부모가 그 클래스를 고른 것이므로 담을 때 옛 기록을 버린다. 깨어난 뒤 꺼져 있는 것도 시작한 것으로 친다. 켤 때까지 시작하지 않는다. 둘 다 시작하지 않았으면 맞는 자식이 곧 올 수 있어 기록을 지킨다.
- 되살리는 중인지(`IsRespawning`)는 보지 않는다. 자식에는 `ApplySavedValues`와 `OnActorArriving`을 부르지 않는다.
- `configure`가 준 값은 게임이 바꾼 값으로 담는다. 그 코드가 불러온 뒤에도 돌면 그 값이 이긴다.
- 게임이 없앤 자식은 부모가 돌아올 때 템플릿의 값으로 돌아온다. 없앤 사실은 담지 않는다.
- 레벨을 내릴 때는 그 레벨의 자식을 담고 쓰지 않은 기록으로 돌려놓는다. 다시 올라오면 쓴다. 이때의 파괴에도 3이 오지만 쓰지 않은 기록이라 그대로 남는다.
- 레벨이 준 부모를 게임이 없애면 `root`나 `parent`로 이어진 기록을 모두 버린다. `OnActorDestroyed`가 올 때 자식은 이미 연결이 끊겨 있으므로 World에 묻지 않는다. 스크립트가 요청하고 아직 걸리지 않은 파괴(`SettleDestroys`)도 같다. 그렇게 파괴를 요청한 자식은 담지 않는다.
- 자식만 재생성하면 어느 함수도 부르지 않는다. ID와 기록의 표시가 그대로 이어진다. 부모를 재생성하면 새 컴포넌트가 자식을 새로 만들므로(47.4절) 템플릿의 값에서 시작한다. 2에서 같은 ID의 처음 값을 갈아 끼운다.

#### 시험

저장과 되살리기(레벨 부모, 클래스와 프리팹으로 만든 부모, 자식의 자식), 부모의 `OnAwake`가 클래스를 바꿈, 부모가 시작한 뒤에 클래스를 정함, 컴포넌트 이름이 같은 두 클래스, 자식을 다시 만들면 템플릿의 값, 되살리는 hook이 자식을 다시 만듦, 첫 자식의 hook에서 담기와 레벨 내리기, 레벨을 내렸다 올리기, 스크립트 단계 안에서 부모나 자식을 없앤 뒤 담기, 자식만 없앤 뒤 두 번 담기, 부모를 없애면 자손의 기록까지 없음, 실행 중에 붙인 컴포넌트의 자식은 담지 않음, 저장하지 않는 부모의 자식은 담지 않음, 위치 Warning이 없음, `SoftEntityId`가 불러온 뒤 자식을 찾음, 스크립트 안에서 바꿔도 ID가 같음, 파괴가 거부되면 옛 자식을 찾음, 난수, 재생성 뒤 값이 다시 쓰이지 않음, 버전 2 읽기와 버전 3의 모든 byte 자르기, 할당 실패마다 기록이 남음.

### 47.15 복제(CHA4b)

UE의 규칙을 따른다(`UChildActorComponent::CreateChildActor`, `PostRepNotifies`). 자식의 클래스나 템플릿이 복제하면 서버만 만들고, 클라이언트는 받은 Actor를 컴포넌트에 잇는다. 복제하지 않으면 양쪽이 저마다 만든다.

- **생성 레코드가 부모 컴포넌트를 말한다.** UE는 컴포넌트의 `ChildActor` 필드를 복제하고, 값이 닿은 뒤에 부모를 적는다. 그러면 자식의 `OnAwake`에서 `IsChildActor()`가 거짓일 수 있다. Rocks는 hook보다 먼저 이어야 하므로(47.4절) 만드는 때에 알아야 한다.
- 클라이언트는 자기 쪽 부모 컴포넌트의 템플릿을 공개 전에 쓴다. UE도 템플릿을 원형으로 삼아 만든다. 쓰지 않으면 복제하지 않는 필드가 클래스 기본값으로 남는다.
- 부모 컴포넌트가 이쪽에 아직 없으면 자식을 **만들기 전에** 기다린다. 부모가 시작할 때까지가 아니라 만들어질 때까지다. 만든 뒤에 템플릿을 쓰면 살아 있는 객체에 쓰는 길이 따로 있어야 하고, 이미 받은 값을 필드마다 가려야 한다. 기다리는 대상은 부모 Actor가 아니라 그 컴포넌트다. 실행 중에 더한 복제 컴포넌트는 Actor보다 늦게 만들어진다(Network와 정함).
- 서버는 자식에서 부모로 의존을 건다. 필터나 그룹 때문에 부모가 올 수 없는 연결과, 가리킬 수 없는 부모 컴포넌트(실행 중에 더했고 복제하지 않는 것)의 자식은 보통의 Actor로 만든다. 뒤의 경우는 서버가 타입마다 한 번 경고한다.
- 자식을 없애는 것은 서버가 정한다. 클라이언트에서 부모 컴포넌트를 해제해도 받은 자식은 없애지 않고 연결만 끊는다(UE `DestroyChildActor`).
- 양쪽이 저마다 만든 자식은 번호가 없어 객체 참조로 가리킬 수 없다. 레벨이 준 부모의 자식은 양쪽에서 ID가 같으므로 `SoftEntityId`로 가리킬 수 있다.

나누기(2027-01-02): 생성 레코드, 기다림, 의존, 받는 쪽은 Network가 GameNetworking에 적고 만든다. 예측(NW11) 뒤에 시작한다. World의 함수는 여기서 만든다.

- 부모 컴포넌트를 묻는 함수(`World::ParentComponentOf`, 이미 있다).
- 부모 컴포넌트, 타입, `SpawnParams`를 받아 시작하지 않은 Actor를 만드는 함수. 템플릿을 공개 전에 쓰고 부모에 잇는다. 받은 Actor의 표시(`MarkActorReceived`)는 부르는 쪽이 한다. 실패하면 아무것도 남기지 않고 오류를 그대로 돌려준다.
- 그 컴포넌트에 이미 다른 자식이 있으면 새것으로 잇고 옛것은 연결만 끊는다. 서버가 클래스를 바꾸면 새 자식의 생성이 옛 자식의 파괴보다 먼저 닿을 수 있다. 옛것은 서버의 파괴가 없앤다.
- 연결 끊기. 부모 컴포넌트를 해제하거나 부모가 없어질 때 받은 자식은 두고 양쪽의 연결만 지운다. 아직 시작하지 않은 자식에도 된다. 끊긴 자식은 보통의 받은 Actor다. 부모의 시작을 기다리지 않고, 숨김도 부모를 따르지 않는다.
